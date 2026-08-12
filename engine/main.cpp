// Entry point + local API bridge.
//
// Two modes:
//   engine.exe --cli                 -> NDJSON request/response loop over stdin/stdout
//   engine.exe [--port N] [--root P] -> minimal single-threaded HTTP server that
//                                       serves the web UI from <root>/web and exposes
//                                       POST /api: {cmd:..., ...} -> JSON response.
//
// The HTTP server is intentionally tiny (no framework; WinSock on Windows,
// POSIX sockets on Linux) so the whole stack stays dependency-free and runnable
// offline on either platform.

// Cross-platform socket shim: WinSock on Windows, plain BSD sockets on POSIX.
#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SOCKET = int;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket(s) ::close(s)
inline int WSAStartup(unsigned short, void*) { return 0; }
inline int WSACleanup() { return 0; }
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
#endif

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "engine.hpp"

using dsa::svc::Session;
using jsn::Value;

// ---------------------------------------------------------------------------
// NDJSON CLI mode: one JSON request per line -> one JSON response per line.
// ---------------------------------------------------------------------------
static int runCli() {
    Session session;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line[0] == '#') continue;
        try {
            Value req = jsn::parse(line);
            Value resp = session.handle(req);
            std::printf("%s\n", jsn::stringify(resp).c_str());
            std::fflush(stdout);
        } catch (const std::exception& e) {
            std::printf("{\"ok\":false,\"error\":\"parse: %s\"}\n", e.what());
            std::fflush(stdout);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Tiny HTTP server
// ---------------------------------------------------------------------------
namespace http {

static SOCKET listenSock = INVALID_SOCKET;
static const std::string kCrlf = "\r\n";

static std::string urlDecode(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int h = hex(in[i + 1]), l = hex(in[i + 2]);
            if (h >= 0 && l >= 0) { out += (char)(h * 16 + l); i += 2; continue; }
        }
        out += in[i];
    }
    return out;
}

static std::string mimeOf(const std::string& path) {
    auto ext = path.substr(path.find_last_of('.') + 1);
    if (ext == "html") return "text/html; charset=utf-8";
    if (ext == "css") return "text/css; charset=utf-8";
    if (ext == "js") return "application/javascript; charset=utf-8";
    if (ext == "json") return "application/json";
    if (ext == "svg") return "image/svg+xml";
    if (ext == "png") return "image/png";
    if (ext == "ico") return "image/x-icon";
    if (ext == "txt") return "text/plain";
    return "application/octet-stream";
}

static std::string pathJoin(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (a.back() == '/' || a.back() == '\\' || b.empty()) return a + b;
    return a + "/" + b;
}

static bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// Serve a single client connection. Handles one request per connection
// (Connection: close) which keeps the server trivially correct.
static void handleClient(SOCKET c, Session* session, std::mutex* mtx,
                         const std::string& root) {
    std::string head;
    char buf[8192];
    bool ok = true;
    // Read request head (up to 64 KB).
    while (head.find("\r\n\r\n") == std::string::npos && head.size() < 1 << 16) {
        int n = recv(c, buf, sizeof(buf), 0);
        if (n <= 0) { ok = false; break; }
        head.append(buf, n);
    }
    if (!ok) { closesocket(c); return; }

    size_t sep = head.find("\r\n\r\n");
    std::string headerBlock = head.substr(0, sep);
    std::string body = head.substr(sep + 4);
    std::istringstream hs(headerBlock);
    std::string reqLine;
    std::getline(hs, reqLine);
    // Trim trailing \r
    if (!reqLine.empty() && reqLine.back() == '\r') reqLine.pop_back();

    std::istringstream rl(reqLine);
    std::string method, target;
    rl >> method >> target;

    // Content-Length
    long contentLen = 0;
    {
        std::string hline;
        while (std::getline(hs, hline)) {
            if (!hline.empty() && hline.back() == '\r') hline.pop_back();
            size_t colon = hline.find(':');
            if (colon == std::string::npos) continue;
            std::string key = hline.substr(0, colon);
            std::string val = hline.substr(colon + 1);
            auto trim = [](std::string s) {
                size_t b = s.find_first_not_of(" \t");
                size_t e = s.find_last_not_of(" \t");
                return b == std::string::npos ? "" : s.substr(b, e - b + 1);
            };
            if (key == "Content-Length" || key == "content-length")
                contentLen = atol(trim(val).c_str());
        }
    }
    while ((long)body.size() < contentLen) {
        int n = recv(c, buf, sizeof(buf), 0);
        if (n <= 0) break;
        body.append(buf, n);
    }

    std::string status = "200 OK", contentType, payload;

    auto respond404 = [&]() {
        status = "404 Not Found";
        contentType = "text/plain; charset=utf-8";
        payload = "not found";
    };

    if (method == "POST" && target == "/api") {
        contentType = "application/json";
        try {
            Value req = jsn::parse(body);
            Value resp;
            {
                std::lock_guard<std::mutex> lk(*mtx);
                resp = session->handle(req);
            }
            payload = jsn::stringify(resp);
        } catch (const std::exception& e) {
            status = "400 Bad Request";
            payload = "{\"ok\":false,\"error\":\"" + std::string(e.what()) + "\"}";
        }
    } else if (method == "GET") {
        std::string p = target;
        size_t q = p.find('?');
        if (q != std::string::npos) p = p.substr(0, q);
        p = urlDecode(p);
        // sanitize: only forward-slash relative paths, no ..
        if (p.empty() || p[0] != '/' || p.find("..") != std::string::npos) { respond404(); }
        else {
            if (p == "/") p = "/index.html";
            std::string full = pathJoin(root, std::string(p.begin() + 1, p.end()));
            if (!readFile(full, payload)) respond404();
            else contentType = mimeOf(full);
        }
    } else {
        status = "405 Method Not Allowed";
        contentType = "text/plain; charset=utf-8";
        payload = "method not allowed";
    }

    std::string resp;
    resp.reserve(payload.size() + 256);
    resp += "HTTP/1.1 " + status + kCrlf;
    resp += "Content-Type: " + contentType + kCrlf;
    resp += "Content-Length: " + std::to_string(payload.size()) + kCrlf;
    resp += "Connection: close" + kCrlf;
    resp += "Access-Control-Allow-Origin: *" + kCrlf;
    resp += "Cache-Control: no-store" + kCrlf;
    resp += kCrlf;
    resp += payload;

    int sent = 0;
    while (sent < (int)resp.size()) {
        int n = send(c, resp.data() + sent, (int)resp.size() - sent, 0);
        if (n <= 0) break;
        sent += n;
    }
    closesocket(c);
}

static void printBanner(int port) {
    std::printf("--------------------------------------------\n");
    std::printf(" Dynamic Network Failure & Routing Engine\n");
    std::printf("--------------------------------------------\n");
    std::printf(" Web UI   : http://127.0.0.1:%d\n", port);
    std::printf(" API      : POST /api  (JSON, one request per body)\n");
    std::printf(" Press Ctrl+C to stop.\n");
    std::fflush(stdout);
}

}  // namespace http

int main(int argc, char* argv[]) {
    std::string root = ".";
    int port = 8080;
    if (const char* envPort = std::getenv("PORT")) {
        int p = std::atoi(envPort);
        if (p > 0) port = p;
    }
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--cli") return runCli();
        if (a == "--port" && i + 1 < argc) port = atoi(argv[++i]);
        if (a == "--root" && i + 1 < argc) root = argv[++i];
        if (a == "--help" || a == "-h") {
            std::printf("usage: engine.exe [--cli] [--port N] [--root P]\n");
            return 0;
        }
    }

    // Resolve the web root: <root>/web if it exists, else root itself.
    {
        std::string candidate = http::pathJoin(root, "web");
        std::ifstream probe(http::pathJoin(candidate, "index.html"));
        if (probe.good()) root = candidate;
    }

    #ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::fprintf(stderr, "WSAStartup failed\n");
        return 1;
    }
#endif

    http::listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (http::listenSock == INVALID_SOCKET) {
        std::fprintf(stderr, "socket() failed\n");
        WSACleanup();
        return 1;
    }
    int reuse = 1;
    setsockopt(http::listenSock, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, sizeof(reuse));
    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(http::listenSock, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        std::fprintf(stderr, "bind() to port %d failed\n", port);
        WSACleanup();
        return 1;
    }
    if (listen(http::listenSock, 16) == SOCKET_ERROR) {
        std::fprintf(stderr, "listen() failed\n");
        WSACleanup();
        return 1;
    }

    http::printBanner(port);
    std::printf(" (serving static files from: %s)\n", root.c_str());
    std::fflush(stdout);

    std::atomic<bool> running{true};
    Session session;
    std::mutex apiMtx;

    while (running) {
        SOCKET c = accept(http::listenSock, nullptr, nullptr);
        if (c == INVALID_SOCKET) {
            if (!running) break;
            continue;
        }
        // One worker thread per connection (short-lived).
        std::thread th([c, &session, &apiMtx, &root]() {
            http::handleClient(c, &session, &apiMtx, root);
        });
        th.detach();
    }
    closesocket(http::listenSock);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}