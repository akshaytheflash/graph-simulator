#include "engine.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cfloat>
#include <cstdlib>
#include <ctime>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <unordered_set>

namespace dsa::svc {

using jsn::Value;

static std::string trimStr(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// JSON helpers for node-id vectors.
static jsn::Value idsOf(const Graph& g, const std::vector<int>& idx) {
    jsn::Array a;
    for (int i : idx) a.push_back(g.node(i).id);
    return jsn::Value(std::move(a));
}
static jsn::Value strsOf(const std::vector<std::string>& v) {
    jsn::Array a;
    for (auto& s : v) a.push_back(s);
    return jsn::Value(std::move(a));
}

Metric parseMetric(const std::string& s) {
    if (s == "latency") return Metric::Latency;
    if (s == "cost") return Metric::Cost;
    if (s == "bandwidth") return Metric::Bandwidth;
    if (s == "custom") return Metric::Custom;
    return Metric::Weight;
}

std::string metricName(Metric m) {
    switch (m) {
        case Metric::Latency: return "latency";
        case Metric::Cost: return "cost";
        case Metric::Bandwidth: return "bandwidth";
        case Metric::Custom: return "custom";
        default: return "weight";
    }
}

static std::string joinIds(const std::vector<int>& idxs, const Graph& g,
                           const std::string& sep = " -> ") {
    std::string out;
    for (size_t i = 0; i < idxs.size(); ++i) {
        if (i) out += sep;
        out += g.node(idxs[i]).id;
    }
    return out;
}

static Value routeJson(const Graph& g, const RouteResult& r) { return alg::pathJson(g, r); }

// ----------------------------------------------------------------------------
// dispatch
// ----------------------------------------------------------------------------
Value Session::handle(const Value& req) {
    std::string cmd = req.getStr("cmd");
    if (cmd.empty()) return Value(jsn::obj({{"ok", false}, {"error", "missing cmd"}}));

    if (cmd == "ping") return Value(jsn::obj({{"ok", true}, {"version", "1.0"}}));
    if (cmd == "graph.get")
        return Value(jsn::obj({{"ok", true}, {"graph", g_.toJson()}}));
    if (cmd == "graph.clear") { g_.clear(); return Value(jsn::obj({{"ok", true}})); }
    if (cmd == "graph.summary")
        return Value(jsn::obj({{"ok", true}, {"summary", g_.toJson()["summary"]}}));

    if (cmd == "graph.addNode") return evAddNode(req);
    if (cmd == "graph.addEdge") return evAddEdge(req);
    if (cmd == "graph.deleteNode") return evDeleteNode(req);
    if (cmd == "graph.deleteEdge") return evDeleteEdge(req);
    if (cmd == "graph.updateEdge") return evUpdateEdge(req);
    if (cmd == "graph.setFailed") return evSetFailed(req);
    if (cmd == "graph.moveNode") return evMoveNode(req);
    if (cmd == "graph.setDirected") return evSetDirected(req);

    if (cmd == "graph.loadText") return evLoadText(req);
    if (cmd == "graph.random") return evRandom(req);
    if (cmd == "graph.preset") return evPreset(req);
    if (cmd == "graph.restoreAll") return evRestoreAll(req);

    if (cmd == "alg.dijkstra" || cmd == "alg.astar" || cmd == "alg.bellmanFord" ||
        cmd == "alg.multimetric" || cmd == "alg.maxBandwidth")
        return evRoute(req);
    if (cmd == "alg.ksp") return evKsp(req);
    if (cmd == "alg.mst") return evMst(req);
    if (cmd == "alg.tarjan") return evTarjan(req);
    if (cmd == "alg.components") return evComponents(req);
    if (cmd == "alg.bfs" || cmd == "alg.dfs") return evBfsDfs(req);
    if (cmd == "alg.scc") return evScc(req);
    if (cmd == "alg.dsu") return evDsu(req);

    if (cmd == "sim.failure") return evFailureSim(req);
    if (cmd == "sim.traffic") return evTraffic(req);
    if (cmd == "sim.reroute") return evReroute(req);

    if (cmd == "analysis.robustness") return evRobustness(req);
    if (cmd == "bench.compare") return evCompare(req);
    if (cmd == "bench.stress") return evStress(req);
    if (cmd == "bench.dynamic") return evDynamicBench(req);
    if (cmd == "animate") return evAnimate(req);

    return Value(jsn::obj({{"ok", false}, {"error", "unknown cmd: " + cmd}}));
}

// ----------------------------------------------------------------------------
// graph mutation
// ----------------------------------------------------------------------------
Value Session::evAddNode(const Value& q) {
    std::string id = q.getStr("id");
    if (id.empty()) return Value(jsn::obj({{"ok", false}, {"error", "node id required"}}));
    if (g_.hasNode(id)) return Value(jsn::obj({{"ok", false}, {"error", "node exists: " + id}}));
    double x = q.getNum("x", -1), y = q.getNum("y", -1);
    if (x < 0 || y < 0) {
        // auto place in a ring near a fresh node
        int n = g_.nodeCount();
        double ang = n * 2.39996;
        int N = g_.nodeCount();
        double R = 320 + 60.0 * (N % 5);
        x = 500 + R * std::cos(ang);
        y = 440 + R * std::sin(ang);
    }
    g_.addNode(id, x, y);
    return Value(jsn::obj({
        {"ok", true},
        {"node", [&]() {
            jsn::Value gt = g_.toJson();
            int ni = g_.nodeCount() - 1;
            return gt["nodes"].arr[ni];
        }()},
    }));
}

Value Session::evAddEdge(const Value& q) {
    std::string from = q.getStr("from"), to = q.getStr("to");
    if (from.empty() || to.empty())
        return Value(jsn::obj({{"ok", false}, {"error", "from/to required"}}));
    if (!g_.hasNode(from)) return Value(jsn::obj({{"ok", false}, {"error", "node not found: " + from}}));
    if (!g_.hasNode(to)) return Value(jsn::obj({{"ok", false}, {"error", "node not found: " + to}}));
    double w = q.getNum("weight", 1.0);
    double lat = q.getNum("latency", 1.0);
    double bw = q.getNum("bandwidth", 100.0);
    double c = q.getNum("cost", 1.0);
    bool directed = q.getBool("directed", g_.directed());
    int64_t id = g_.addEdge(from, to, w, lat, bw, c, directed);
    if (id == 0) return Value(jsn::obj({{"ok", false}, {"error", "failed to add edge"}}));
    return Value(jsn::obj({{"ok", true}, {"edgeId", id}}));
}

Value Session::evDeleteNode(const Value& q) {
    std::string id = q.getStr("id");
    if (!g_.deleteNode(id))
        return Value(jsn::obj({{"ok", false}, {"error", "node not found: " + id}}));
    return Value(jsn::obj({{"ok", true}}));
}

Value Session::evDeleteEdge(const Value& q) {
    std::string from = q.getStr("from"), to = q.getStr("to");
    bool removed = false;
    if (!from.empty() && !to.empty())
        removed = g_.deleteEdgePair(from, to);
    if (q.getInt("edgeId", -1) >= 0) {
        removed = g_.deleteEdgeId(q.getInt("edgeId")) || removed;
    }
    if (!removed) return Value(jsn::obj({{"ok", false}, {"error", "edge not found"}}));
    return Value(jsn::obj({{"ok", true}}));
}

Value Session::evUpdateEdge(const Value& q) {
    std::vector<int64_t> ids = resolveEdgeIds(q);
    if (ids.empty()) return Value(jsn::obj({{"ok", false}, {"error", "edge not found"}}));
    bool hasUpd = q["weight"].isNumber() || q["latency"].isNumber() ||
                  q["bandwidth"].isNumber() || q["cost"].isNumber();
    for (int64_t id : ids) {
        if (hasUpd) {
            double w = q.getNum("weight", -1), lat = q.getNum("latency", -1),
                   bw = q.getNum("bandwidth", -1), c = q.getNum("cost", -1);
            g_.updateEdge(id, w >= 0 ? &w : nullptr, lat >= 0 ? &lat : nullptr,
                          bw >= 0 ? &bw : nullptr, c >= 0 ? &c : nullptr, nullptr);
        }
        if (q["failed"].isBool()) g_.setEdgeFailed(id, q.getBool("failed"));
    }
    return Value(jsn::obj({{"ok", true}, {"updated", (long long)ids.size()}}));
}

Value Session::evSetFailed(const Value& q) {
    std::string kind = q.getStr("kind");  // "node" | "edge"
    bool f = q.getBool("failed");
    if (kind == "node") {
        std::string id = q.getStr("id");
        if (!g_.setNodeFailed(id, f))
            return Value(jsn::obj({{"ok", false}, {"error", "node not found: " + id}}));
        return Value(jsn::obj({{"ok", true}}));
    }
    if (kind == "edge") {
        auto ids = resolveEdgeIds(q);
        if (ids.empty()) return Value(jsn::obj({{"ok", false}, {"error", "edge not found"}}));
        for (int64_t id : ids) g_.setEdgeFailed(id, f);
        return Value(jsn::obj({{"ok", true}, {"updated", (long long)ids.size()}}));
    }
    return Value(jsn::obj({{"ok", false}, {"error", "kind must be node|edge"}}));
}

Value Session::evRestoreAll(const Value& q) {
    for (auto& n : g_.nodesMutAll()) n.failed = false;
    for (auto& e : g_.edgesMutAll()) e.failed = false;
    return Value(jsn::obj({{"ok", true}}));
}

Value Session::evMoveNode(const Value& q) {
    std::string id = q.getStr("id");
    double x = q.getNum("x"), y = q.getNum("y");
    if (!g_.setNodePos(id, x, y))
        return Value(jsn::obj({{"ok", false}, {"error", "node not found: " + id}}));
    return Value(jsn::obj({{"ok", true}}));
}

Value Session::evSetDirected(const Value& q) {
    bool d = q.getBool("directed");
    g_.setDirected(d);
    return Value(jsn::obj({{"ok", true}, {"directed", d}}));
}

// ----------------------------------------------------------------------------
// text mode
// ----------------------------------------------------------------------------
Value Session::evLoadText(const Value& q) {
    std::string text = q.getStr("text");

    // normalize line endings
    std::string line;
    std::istringstream iss(text);
    std::vector<std::string> lines;
    while (std::getline(iss, line)) {
        // trim
        size_t b = line.find_first_not_of(" \t\r");
        lines.push_back(b == std::string::npos ? "" : line.substr(b));
    }
    std::string section;
    std::vector<std::string> nodes;
    struct EL { std::string f, t; double w, lat, bw, c; };
    std::vector<EL> edges;
    bool directed = false;
    auto upper = [](const std::string& s) {
        std::string u = s;
        std::transform(u.begin(), u.end(), u.begin(),
                       [](unsigned char c) { return (char)std::toupper(c); });
        return u;
    };
    for (auto& raw : lines) {
        if (raw.empty()) continue;
        if (raw[0] == '#') continue;
        std::string up = upper(raw);
        if (up == "NODES" || up == "NODE") { section = "NODES"; continue; }
        if (up == "EDGES" || up == "EDGE") { section = "EDGES"; continue; }
        if (up == "DIRECTED") { directed = true; continue; }
        if (up == "UNDIRECTED") { directed = false; continue; }
        std::vector<std::string> tok;
        size_t pos = 0;
        std::string t;
        while ((pos = raw.find_first_of(" \t")) != std::string::npos) {
            t = raw.substr(0, pos);
            if (!t.empty()) tok.push_back(trimStr(t));
            raw = raw.substr(pos + 1);
        }
        if (!raw.empty()) tok.push_back(trimStr(raw));
        if (section == "NODES") {
            if (!tok.empty()) nodes.push_back(tok[0]);
        } else if (section == "EDGES") {
            if (tok.size() >= 2) {
                EL e{tok[0], tok[1], 1.0, 1.0, 100.0, 1.0};
                if (tok.size() >= 3) e.w = atof(tok[2].c_str());
                if (tok.size() >= 4) e.lat = atof(tok[3].c_str());
                if (tok.size() >= 5) e.bw = atof(tok[4].c_str());
                if (tok.size() >= 6) e.c = atof(tok[5].c_str());
                edges.push_back(e);
            }
        }
    }
    if (nodes.empty()) return Value(jsn::obj({{"ok", false}, {"error", "no NODES section"}}));
    g_.clear();
    g_.setDirected(directed);
    double R = 260, cx = 500, cy = 440;
    int n = (int)nodes.size();
    for (int i = 0; i < n; ++i) {
        double ang = 2.0 * 3.14159265358979323846 * i / std::max(1, n);
        g_.addNode(nodes[i], cx + R * std::cos(ang), cy + R * std::sin(ang));
    }
    for (auto& e : edges)
        g_.addEdge(e.f, e.t, e.w, e.lat, e.bw, e.c, directed);
    return Value(jsn::obj({{"ok", true}, {"graph", g_.toJson()}}));
}

// ----------------------------------------------------------------------------
// random graph generator (seeded -> reproducible)
// ----------------------------------------------------------------------------
Value Session::evRandom(const Value& q) {
    long long nn = q.getInt("nodes", 10), mm = q.getInt("edges", 15);
    bool dir = q.getBool("directed");
    bool conn = q.getBool("connected", true);
    long long wmin = q.getInt("wmin", 1), wmax = q.getInt("wmax", 100);
    unsigned seed = (unsigned)q.getInt("seed", 12345);

    nn = std::min<long long>(nn, 100000);
    long long maxEdges = dir ? nn * (nn - 1) : nn * (nn - 1) / 2;
    mm = std::min<long long>(mm, std::max<long long>(0, maxEdges));
    if (nn == 0) mm = 0;

    std::mt19937 rng(seed);
    auto rx = [&]() { return (double)(rng() % 10000) / 10.0; };
    auto rw = [&]() { return (double)(wmin + (rng() % (unsigned)std::max<long long>(1, wmax - wmin + 1))); };

    g_.clear();
    g_.setDirected(dir);
    // coordinates: pseudo-grid for large graphs keeps A* geometry meaningful
    bool big = nn > 2000;
    int cols = big ? (int)std::ceil(std::sqrt((double)nn * 1.5)) : 1;
    for (long long i = 0; i < nn; ++i) {
        double x, y;
        if (big) {
            int col = (int)(i % cols), row = (int)(i / cols);
            x = 90 + col * 820.0 / cols + (rng() % 40) / 10.0;
            y = 90 + row * 820.0 / (nn / cols + 1) + (rng() % 40) / 10.0;
        } else {
            x = rx();
            y = rx();
        }
        g_.addNode(std::to_string(i), x, y);
    }
    std::set<std::pair<int, int>> used;
    auto tryAdd = [&](int a, int b) -> bool {
        if (a >= nn || b >= nn || a == b) return false;
        if (dir) {
            if (used.count({a, b})) return false;
            used.insert({a, b});
        } else {
            if (used.count({a, b}) || used.count({b, a})) return false;
            used.insert({a, b});
        }
        double w = rw();
        g_.addEdge(std::to_string(a), std::to_string(b), w, 0.05 + w / 5.0,
                   (double)(5 + rng() % 500), 1.0 + w / 10.0, dir);
        return true;
    };
    // spanning tree for connectivity
    long long added = 0;
    if (conn && nn > 1) {
        std::vector<int> p(nn);
        for (int i = 0; i < nn; ++i) p[i] = i;
        for (int i = nn - 1; i > 0; --i) {
            int j = rng() % (i + 1);
            std::swap(p[i], p[j]);
        }
        for (int i = 1; i < nn; ++i) {
            if (tryAdd(p[i], p[i - 1])) ++added;
        }
    }
    long long attempts = 0;
    while (added < mm && attempts < mm * 50 + 100) {
        int a = (int)(rng() % nn), b = (int)(rng() % nn);
        if (tryAdd(a, b)) ++added;
        ++attempts;
    }
    return Value(jsn::obj({{"ok", true}, {"graph", g_.toJson()}}));
}

// ----------------------------------------------------------------------------
// presets
// ----------------------------------------------------------------------------
Value Session::evPreset(const Value& q) {
    std::string name = q.getStr("name");
    g_.clear();
    g_.setDirected(false);
    auto addN = [&](const std::string& id, double x, double y) { g_.addNode(id, x, y); };
    auto addE = [&](const std::string& a, const std::string& b, double w, double lat,
                    double bw, double c) { g_.addEdge(a, b, w, lat, bw, c, false); };

    if (name == "tiny") {
        addN("A", 220, 320); addN("B", 440, 180); addN("C", 430, 470);
        addN("D", 660, 320); addN("E", 830, 200);
        addE("A", "B", 4, 22, 100, 3); addE("A", "C", 2, 12, 90, 1);
        addE("B", "C", 1, 8, 120, 2); addE("B", "D", 5, 30, 60, 4);
        addE("C", "D", 8, 44, 55, 6); addE("C", "E", 10, 60, 40, 9);
        addE("D", "E", 2, 11, 200, 1);
    } else if (name == "weighted") {
        // 4x3 grid
        std::string ids[4][3];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 3; ++c) {
                ids[r][c] = std::string(1, (char)('A' + r * 3 + c));
                addN(ids[r][c], 200 + c * 240, 150 + r * 220);
            }
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 3; ++c) {
                if (c + 1 < 3) addE(ids[r][c], ids[r][c + 1], 5 + (r + c), 20 + (r + c) * 4, 90, 2 + (r * c) % 4);
                if (r + 1 < 4) addE(ids[r][c], ids[r + 1][c], 7 + ((r * 2 + c) % 5), 25 + (r + c) * 3, 75, 3 + (r + c) % 3);
            }
        addE("B", "H", 2, 9, 300, 1);  // shortcut
    } else if (name == "disconnected") {
        addN("A", 200, 220); addN("B", 340, 340); addN("C", 210, 500);
        addN("D", 760, 240); addN("E", 880, 400); addN("F", 740, 540);
        addE("A", "B", 3, 15, 100, 1); addE("B", "C", 4, 20, 90, 2); addE("C", "A", 5, 25, 80, 2);
        addE("D", "E", 2, 10, 150, 1); addE("E", "F", 3, 15, 120, 1); addE("F", "D", 4, 18, 110, 2);
    } else if (name == "bridges") {
        // two triangles joined by a single bridge edge B-E
        addN("A", 180, 200); addN("B", 360, 260); addN("C", 200, 460);
        addN("D", 700, 200); addN("E", 860, 420); addN("F", 640, 520); addN("G", 860, 560);
        addE("A", "B", 2, 10, 100, 1); addE("B", "C", 3, 14, 90, 2); addE("C", "A", 4, 16, 85, 1);
        addE("B", "E", 1, 30, 5, 9);  // THE bridge
        addE("D", "E", 3, 12, 80, 1); addE("E", "F", 2, 10, 95, 1); addE("F", "D", 5, 22, 60, 3);
        addE("E", "G", 4, 18, 70, 2); addE("G", "F", 2, 9, 110, 1);
    } else if (name == "articulation") {
        // two dense clusters joined at articulation node E
        addN("A", 180, 200); addN("B", 360, 180); addN("C", 200, 420); addN("D", 380, 400);
        addN("E", 550, 320);  // articulation
        addN("F", 720, 200); addN("G", 740, 420); addN("H", 900, 300);
        addE("A", "B", 2, 10, 100, 1); addE("B", "D", 3, 12, 90, 2); addE("D", "C", 4, 15, 60, 3);
        addE("C", "A", 5, 18, 70, 2); addE("A", "D", 6, 25, 40, 4); addE("B", "C", 7, 30, 30, 5);
        addE("B", "E", 2, 9, 120, 1); addE("C", "E", 2, 10, 110, 1);   // E is on every crossing
        addE("E", "F", 2, 9, 130, 1); addE("E", "G", 3, 12, 100, 2);
        addE("F", "H", 4, 15, 70, 2); addE("G", "H", 2, 9, 120, 1); addE("F", "G", 3, 12, 90, 1);
    } else if (name == "dense") {
        for (int i = 0; i < 12; ++i)
            addN(std::to_string(i), 150 + (i % 3) * 320, 120 + (i / 3) * 220);
        for (int i = 0; i < 12; ++i)
            for (int j = i + 1; j < 12; ++j)
                addE(std::to_string(i), std::to_string(j), 1 + ((i * j) % 12),
                     8 + (i + j) % 20, 60 + (i + j) % 200, 1 + (i + j) % 5);
    } else if (name == "sparse") {
        for (int i = 0; i < 16; ++i) {
            double ang = i * 0.3927;
            addN(std::to_string(i), 500 + 360 * std::cos(ang), 440 + 260 * std::sin(ang));
        }
        for (int i = 0; i < 16; ++i)
            addE(std::to_string(i), std::to_string((i + 1) % 16), 3 + i % 5, 12 + i * 2, 70, 2);
        for (int i = 0; i < 16; i += 2)
            addE(std::to_string(i), std::to_string((i + 8) % 16), 6, 30, 45, 4);
    } else if (name == "stress") {
        for (int i = 0; i < 200; ++i) addN(std::to_string(i), 40 + (i % 40) * 25, 40 + (i / 40) * 25);
        for (int i = 0; i < 200; ++i) {
            addE(std::to_string(i), std::to_string((i + 1) % 200), 1 + i % 9, 10, 100, 1);
            if (i % 3 == 0)
                addE(std::to_string(i), std::to_string((i + 40) % 200), 2 + i % 7, 15, 80, 2);
        }
    } else {
        return Value(jsn::obj({{"ok", false}, {"error", "unknown preset: " + name}}));
    }
    return Value(jsn::obj({{"ok", true}, {"graph", g_.toJson()}}));
}

// ----------------------------------------------------------------------------
// routing algorithms
// ----------------------------------------------------------------------------
Metric Session::metricOfQuery(const Value& q, Metric def) const {
    return parseMetric(q.getStr("metric", metricName(def)));
}

static double getW3(const Value& q) { return q.getNum("w3", 1.0); }

Value Session::evRoute(const Value& q) {
    std::string cmd = q.getStr("cmd");
    std::string source = q.getStr("source"), target = q.getStr("target");
    int s = g_.nodeIndex(source), t = g_.nodeIndex(target);
    if (s < 0 || t < 0)
        return Value(jsn::obj({{"ok", false}, {"error", "source/target node not found"}}));
    if (g_.node(s).failed || g_.node(t).failed)
        return Value(jsn::obj({{"ok", false}, {"error", "source/target node is failed"}}));
    Metric m = metricOfQuery(q);
    double w1 = q.getNum("w1", 1.0), w2 = q.getNum("w2", 1.0), w3 = q.getNum("w3", 1.0);
    double scale = q.getNum("heuristicScale", 1.0);
    bool steps = q.getBool("steps", false);
    size_t maxSteps = (size_t)q.getInt("maxSteps", 500);

    RouteResult r;
    bool useBandwidth = (cmd == "alg.maxBandwidth") || m == Metric::Bandwidth;
    if (useBandwidth) {
        r = alg::maxBandwidthPath(g_, s, t, steps, maxSteps);
    } else if (cmd == "alg.dijkstra") {
        r = alg::dijkstra(g_, s, t, m, w1, w2, w3, steps, maxSteps);
    } else if (cmd == "alg.astar") {
        r = alg::aStar(g_, s, t, m, w1, w2, w3, scale, steps, maxSteps);
    } else if (cmd == "alg.bellmanFord") {
        alg::BellmanResult br = alg::bellmanFord(g_, s, t, m, w1, w2, w3);
        jsn::Object out = {{"ok", true},
                             {"cmd", cmd},
                             {"metric", metricName(m)},
                             {"source", source},
                             {"target", target},
                             {"found", br.found},
                             {"cost", br.cost},
                             {"negCycle", br.negCycle},
                             {"edgesRelaxed", br.edgesRelaxed},
                             {"timeMs", br.timeMs},
                             {"algo", "Bellman-Ford"}};
        if (br.found) {
            out.push_back({"nodes", idsOf(g_, br.pathIdx)});
        }
        if (br.negCycle) {
            jsn::Array cyc;
            for (int x : br.cycle) cyc.push_back(g_.node(x).id);
            out.push_back({"cycle", Value(std::move(cyc))});
        }
        return Value(std::move(out));
    } else {  // multimetric
        m = Metric::Custom;
        r = alg::dijkstra(g_, s, t, m, w1, w2, w3, steps, maxSteps);
    }
    Value out = routeJson(g_, r);
    jsn::Object extra = {
        {"ok", true},
        {"cmd", cmd},
        {"metric", useBandwidth ? "bandwidth" : metricName(m)},
        {"source", source},
        {"target", target},
        {"algo", cmd == "alg.astar" ? "A*" : (useBandwidth ? "Max-Bandwidth" : "Dijkstra")},
        {"heuristicScale", scale},
    };
    for (auto& kv : out.obj) extra.push_back(kv);
    return Value(std::move(extra));
}

Value Session::evKsp(const Value& q) {
    std::string source = q.getStr("source"), target = q.getStr("target");
    int s = g_.nodeIndex(source), t = g_.nodeIndex(target);
    if (s < 0 || t < 0)
        return Value(jsn::obj({{"ok", false}, {"error", "source/target node not found"}}));
    Metric m = metricOfQuery(q);
    if (m == Metric::Bandwidth) m = Metric::Weight;
    int k = (int)q.getInt("k", 5);
    double timeMs = 0;
    auto paths = alg::kShortestPaths(g_, s, t, m, 1.0, 1.0, 1.0, k, timeMs);
    jsn::Array list;
    for (size_t i = 0; i < paths.size(); ++i) {
        jsn::Array nodes, edges;
        for (auto& nid : paths[i].nodes) nodes.push_back(nid);
        for (auto eid : paths[i].edges) edges.push_back(eid);
        list.push_back(Value(jsn::obj({
            {"rank", (long long)(i + 1)},
            {"cost", paths[i].cost},
            {"nodes", std::move(nodes)},
            {"edges", std::move(edges)},
            {"edgesCount", (long long)paths[i].edgeCount()},
        })));
    }
    return Value(jsn::obj({
        {"ok", true},
        {"metric", metricName(m)},
        {"k", (long long)k},
        {"kReturned", (long long)paths.size()},
        {"timeMs", timeMs},
        {"paths", std::move(list)},
    }));
}

Value Session::evMst(const Value& q) {
    std::string algo = q.getStr("algo", "kruskal");
    bool steps = q.getBool("steps", false);
    size_t maxSteps = (size_t)q.getInt("maxSteps", 500);
    alg::MstResult res =
        algo == "prim" ? alg::prim(g_, steps, maxSteps) : alg::kruskal(g_, steps, maxSteps);
    jsn::Array edges;
    for (auto& e : res.edges)
        edges.push_back(Value(jsn::obj({
            {"from", e.from}, {"to", e.to}, {"weight", e.weight},
        })));
    return Value(jsn::obj({
        {"ok", true},
        {"algo", algo},
        {"edges", std::move(edges)},
        {"totalWeight", res.totalWeight},
        {"edgeCount", (long long)res.edges.size()},
        {"considered", res.edgesConsidered},
        {"timeMs", res.timeMs},
        {"connected", res.connected},
        {"truncated", res.truncated},
        {"steps", Value(res.steps)},
    }));
}

Value Session::evTarjan(const Value& q) {
    bool steps = q.getBool("steps", false);
    size_t maxSteps = (size_t)q.getInt("maxSteps", 500);
    TarjanResult tr = alg::tarjan(g_, steps, maxSteps);
    jsn::Array bridges, arts;
    for (auto& b : tr.bridges)
        bridges.push_back(Value(jsn::obj(
            {{"from", b.from}, {"to", b.to}, {"impact", b.impact}})));
    for (auto& a : tr.arts)
        arts.push_back(Value(jsn::obj(
            {{"node", a.node}, {"componentsAfter", a.componentsAfter}, {"disconnected", a.disconnected}})));
    return Value(jsn::obj({
        {"ok", true},
        {"bridges", std::move(bridges)},
        {"articulationPoints", std::move(arts)},
        {"bridgeCount", (long long)tr.bridges.size()},
        {"artPointCount", (long long)tr.arts.size()},
        {"timeMs", tr.timeMs},
        {"truncated", tr.truncated},
        {"steps", Value(tr.steps)},
    }));
}

Value Session::evComponents(const Value& q) {
    auto comps = alg::connectedComponents(g_);
    jsn::Array list;
    for (auto& c : comps) {
        jsn::Array nodes;
        for (int x : c.nodes) nodes.push_back(g_.node(x).id);
        list.push_back(Value(jsn::obj({
            {"nodes", std::move(nodes)},
            {"order", (long long)c.order()},
        })));
    }
    return Value(jsn::obj({
        {"ok", true},
        {"components", std::move(list)},
        {"count", (long long)comps.size()},
    }));
}

Value Session::evBfsDfs(const Value& q) {
    std::string src = q.getStr("source");
    int s = g_.nodeIndex(src);
    if (s < 0) return Value(jsn::obj({{"ok", false}, {"error", "node not found"}}));
    bool steps = q.getBool("steps", false);
    size_t maxSteps = (size_t)q.getInt("maxSteps", 1000);
    RouteResult r = q.getStr("cmd") == "alg.dfs" ? alg::dfs(g_, s, steps, maxSteps)
                                                 : alg::bfs(g_, s, steps, maxSteps);
    jsn::Array order;
    for (int x : r.pathIdx) order.push_back(g_.node(x).id);
    return Value(jsn::obj({
        {"ok", true},
        {"algo", q.getStr("cmd") == "alg.dfs" ? "DFS" : "BFS"},
        {"source", src},
        {"order", std::move(order)},
        {"nodesVisited", r.nodesVisited},
        {"edgesRelaxed", r.edgesRelaxed},
        {"timeMs", r.timeMs},
        {"steps", Value(r.stepsVec)},
        {"truncated", r.truncated},
    }));
}

Value Session::evScc(const Value& q) {
    auto comps = alg::scc(g_);
    jsn::Array list;
    for (auto& c : comps) {
        jsn::Array nodes;
        for (int x : c) nodes.push_back(g_.node(x).id);
        list.push_back(Value(jsn::obj({ {"nodes", std::move(nodes)}, {"order", (long long)c.size()} })));
    }
    return Value(jsn::obj({{"ok", true}, {"components", std::move(list)}, {"count", (long long)comps.size()}}));
}

Value Session::evDsu(const Value& q) {
    // Build a DSU from the active (undirected view) edges and report groups.
    int V = g_.nodeCount();
    alg::DSU dsu(V);
    for (const auto& e : g_.edges()) {
        if (!g_.edgeActive(e)) continue;
        int a = g_.nodeIndex(e.from), b = g_.nodeIndex(e.to);
        if (a >= 0 && b >= 0) dsu.unite(a, b);
    }
    std::vector<int> presentCounts(V, 0);
    std::vector<int> present;
    std::set<int> distinctRoots;
    for (int i = 0; i < V; ++i)
        if (!g_.node(i).failed) {
            present.push_back(i);
            int r = dsu.find(i);
            distinctRoots.insert(r);
            presentCounts[r]++;
        }
    long long unionsPerformed = (long long)(present.size()) - (long long)distinctRoots.size();
    jsn::Array groups;
    std::map<int, jsn::Array> byRoot;
    for (int i : present) byRoot[dsu.find(i)].push_back(g_.node(i).id);
    for (auto& kv : byRoot) {
        groups.push_back(Value(jsn::obj({
            {"root", g_.node(kv.first).id},
            {"size", (long long)kv.second.size()},
            {"members", Value(kv.second)},
        })));
    }
    long long maxRank = 0;
    for (int i = 0; i < V; ++i) maxRank = std::max<long long>(maxRank, dsu.rank(i));
    return Value(jsn::obj({
        {"ok", true},
        {"groups", std::move(groups)},
        {"groupCount", (long long)byRoot.size()},
        {"unionsPerformed", unionsPerformed},
        {"maxUnionRank", maxRank},
        {"note", "Path compression + union by rank; groups over active edges"},
    }));
}

// ----------------------------------------------------------------------------
// failure simulation
// ----------------------------------------------------------------------------
Value Session::evFailureSim(const Value& q) {
    std::string type = q.getStr("type", "edges");
    long long count = q.getInt("count", 5);
    unsigned seed = (unsigned)q.getInt("seed", 99);
    std::mt19937 rng(seed);

    // ---- choose a pair sample BEFORE failures are applied -----------------
    std::vector<int> full;
    for (int i = 0; i < g_.nodeCount(); ++i)
        if (!g_.node(i).failed) full.push_back(i);
    long long maxSrcs = g_.nodeCount() > 4000 ? 60 : (long long)full.size();
    struct Pair { int a, b; bool connBefore; };
    std::vector<Pair> pairs;
    std::vector<std::vector<int64_t>> pEdges;
    {
        std::vector<int> srcs = full;
        std::shuffle(srcs.begin(), srcs.end(), rng);
        if ((long long)srcs.size() > maxSrcs) srcs.resize(maxSrcs);
        long long budget = 4000;
        for (int a : srcs) {
            if (budget <= 0) break;
            for (int b : srcs) {
                if (b <= a) continue;
                if (budget-- <= 0) break;
                RouteResult r = alg::dijkstra(g_, a, b, Metric::Weight, 1, 1, 1, false, 0);
                bool conn = r.found;
                pairs.push_back({a, b, conn});
                if (conn) pEdges.push_back(r.pathEdges);
            }
        }
    }
    bool beforeConn = alg::connectedComponents(g_).size() == 1;

    // ---- select failures ------------------------------------------------
    jsn::Array applied;
    std::vector<int64_t> edgeIds;
    std::vector<int> nodeIds;
    for (const auto& e : g_.edges()) if (g_.edgeActive(e)) edgeIds.push_back(e.id);
    for (int i = 0; i < g_.nodeCount(); ++i) if (!g_.node(i).failed) nodeIds.push_back(i);

    auto applyEdge = [&](int64_t id) {
        const Edge* e = g_.edgeById(id);
        if (!e) return;
        g_.setEdgeFailed(id, true);
        applied.push_back(jsn::Value(jsn::obj({{"kind", "edge"}, {"from", e->from},
                                             {"to", e->to}, {"id", id}})));
    };
    auto applyNode = [&](const std::string& id) {
        g_.setNodeFailed(id, true);
        applied.push_back(jsn::Value(jsn::obj({{"kind", "node"}, {"id", id}})));
    };

    if (type == "edges") {
        std::shuffle(edgeIds.begin(), edgeIds.end(), rng);
        long long take = std::min<long long>(count, (long long)edgeIds.size());
        for (long long i = 0; i < take; ++i) applyEdge(edgeIds[i]);
    } else if (type == "nodes") {
        std::shuffle(nodeIds.begin(), nodeIds.end(), rng);
        long long take = std::min<long long>(count, (long long)nodeIds.size());
        for (long long i = 0; i < take; ++i) applyNode(g_.node(nodeIds[i]).id);
    } else if (type == "topDegree") {
        std::sort(nodeIds.begin(), nodeIds.end(), [&](int a, int b) {
            return g_.degree(a) > g_.degree(b);
        });
        long long take = std::min<long long>(count, (long long)nodeIds.size());
        for (long long i = 0; i < take; ++i) applyNode(g_.node(nodeIds[i]).id);
    } else {
        auto tr = alg::tarjan(g_);
        if (type == "criticalEdges") {
            std::set<std::string> crit;
            for (auto& b : tr.bridges) { crit.insert(b.from + "\x1f" + b.to); crit.insert(b.to + "\x1f" + b.from); }
            std::vector<int64_t> chosen;
            for (auto& e : g_.edges())
                if (g_.edgeActive(e) && crit.count(e.from + "\x1f" + e.to)) chosen.push_back(e.id);
            std::shuffle(chosen.begin(), chosen.end(), rng);
            long long take = std::min<long long>(count, (long long)chosen.size());
            for (long long i = 0; i < take; ++i) applyEdge(chosen[i]);
        } else {
            std::vector<std::string> chosen;
            for (auto& a : tr.arts) chosen.push_back(a.node);
            std::shuffle(chosen.begin(), chosen.end(), rng);
            long long take = std::min<long long>(count, (long long)chosen.size());
            for (long long i = 0; i < take; ++i) applyNode(chosen[i]);
        }
    }

    auto afterComps = alg::connectedComponents(g_);
    bool afterConn = afterComps.size() == 1;

    std::unordered_set<int64_t> failedEdges;
    std::set<std::string> failedNodes;
    for (auto& e : g_.edges()) if (e.failed) failedEdges.insert(e.id);
    for (auto& n : g_.nodesExport()) if (n.failed) failedNodes.insert(n.id);

    long long affected = 0, recovered = 0, lost = 0;
    size_t k = 0;
    for (auto& pr : pairs) {
        if (!pr.connBefore) continue;
        bool interrupted = false;
        if (k < pEdges.size()) {
            for (int64_t eid : pEdges[k])
                if (failedEdges.count(eid)) { interrupted = true; break; }
            if (!interrupted)
                for (int64_t eid : pEdges[k]) {
                    const Edge* e = g_.edgeById(eid);
                    if (e && (failedNodes.count(e->from) || failedNodes.count(e->to))) { interrupted = true; break; }
                }
        }
        ++k;
        if (!interrupted) continue;
        affected++;
        RouteResult now = alg::dijkstra(g_, pr.a, pr.b, Metric::Weight, 1, 1, 1, false, 0);
        if (now.found) recovered++; else lost++;
    }

    return jsn::Value(jsn::obj({
        {"ok", true},
        {"type", type},
        {"count", (long long)applied.size()},
        {"failures", std::move(applied)},
        {"beforeComponents", beforeConn ? 1LL : 0LL},
        {"afterComponents", (long long)afterComps.size()},
        {"afterConnected", afterConn},
        {"routesAffected", affected},
        {"routesRecovered", recovered},
        {"routesLost", lost},
        {"tests", (long long)pairs.size()},
        {"note", "routesAffected = sampled pairs whose previous shortest route used a "
                 "failed element; recovered = those still connected via any route."},
    }));
}

// ----------------------------------------------------------------------------
// traffic simulation
// ----------------------------------------------------------------------------
Value Session::evTraffic(const Value& q) {
    Metric m = metricOfQuery(q);
    double w1 = q.getNum("w1", 1.0), w2 = q.getNum("w2", 1.0), w3 = q.getNum("w3", 1.0);
    g_.resetCongestion();
    Value reqs = q["requests"];
    std::vector<std::string> fromIds, toIds;
    std::vector<double> packets;
    for (auto& r : reqs.arr) {
        fromIds.push_back(r.getStr("source"));
        toIds.push_back(r.getStr("target"));
        packets.push_back(r.getNum("packets", 100));
    }

    // 1) naive shortest-path-first routing
    std::vector<double> edgeLoad(g_.edges().size(), 0.0);
    jsn::Array delivered1;
    long long ok1 = 0, failed1 = 0;
    for (size_t i = 0; i < fromIds.size(); ++i) {
        int a = g_.nodeIndex(fromIds[i]), b = g_.nodeIndex(toIds[i]);
        if (a < 0 || b < 0) { failed1++; continue; }
        RouteResult r = m == Metric::Bandwidth ? alg::maxBandwidthPath(g_, a, b, false, 0)
                                               : alg::dijkstra(g_, a, b, m, w1, w2, w3, false, 0);
        if (!r.found) { failed1++; continue; }
        ok1++;
        delivered1.push_back(Value(jsn::obj({
            {"source", fromIds[i]}, {"target", toIds[i]}, {"packets", packets[i]},
            {"cost", r.cost},
            {"nodes", idsOf(g_, r.pathIdx)},
        })));
        for (int64_t eid : r.pathEdges) {
            const Edge* e = g_.edgeById(eid);
            if (e) { size_t _p; if (g_.edgePos(eid, _p)) edgeLoad[_p] += packets[i]; }
        }
    }
    jsn::Array congested1;
    double maxCong1 = 0;
    for (size_t i = 0; i < g_.edges().size(); ++i) {
        auto& e = g_.edgeRef(i);
        double load = edgeLoad[i];
        g_.setEdgeCongestion(e.id, e.bandwidth > 0 ? load / e.bandwidth : 0);
        maxCong1 = std::max(maxCong1, load / std::max(1.0, e.bandwidth));
        if (e.bandwidth > 0 && load > e.bandwidth)
            congested1.push_back(Value(jsn::obj({
                {"from", e.from}, {"to", e.to}, {"load", load},
                {"bandwidth", e.bandwidth}, {"overloadT", load / e.bandwidth},
            })));
    }

    // 2) congestion-aware routing (score includes congestion term)
    g_.resetCongestion();
    std::vector<double> edgeLoad2(g_.edges().size(), 0.0);
    jsn::Array delivered2;
    long long ok2 = 0, failed2 = 0;
    for (size_t i = 0; i < fromIds.size(); ++i) {
        int a = g_.nodeIndex(fromIds[i]), b = g_.nodeIndex(toIds[i]);
        if (a < 0 || b < 0) { failed2++; continue; }
        g_.resetCongestion();
        RouteResult r = alg::dijkstra(g_, a, b, Metric::Custom, w1, w2, 5.0, false, 0);
        if (!r.found) { failed2++; continue; }
        ok2++;
        delivered2.push_back(Value(jsn::obj({
            {"source", fromIds[i]}, {"target", toIds[i]}, {"packets", packets[i]},
            {"cost", r.cost},
            {"nodes", idsOf(g_, r.pathIdx)},
        })));
        for (int64_t eid : r.pathEdges) {
            const Edge* e = g_.edgeById(eid);
            if (e) { size_t _p; if (g_.edgePos(eid, _p)) edgeLoad2[_p] += packets[i]; }
        }
    }
    jsn::Array congested2;
    double maxCong2 = 0;
    for (size_t i = 0; i < g_.edges().size(); ++i) {
        auto& e = g_.edgeRef(i);
        double load = edgeLoad2[i];
        maxCong2 = std::max(maxCong2, load / std::max(1.0, e.bandwidth));
        if (e.bandwidth > 0 && load > e.bandwidth)
            congested2.push_back(Value(jsn::obj({
                {"from", e.from}, {"to", e.to}, {"load", load},
                {"bandwidth", e.bandwidth}, {"overloadT", load / e.bandwidth},
            })));
    }

    // persist final load state for the visualizer
    g_.resetCongestion();
    for (size_t i = 0; i < g_.edges().size(); ++i)
        if (edgeLoad[i] > 0) g_.setEdgeCongestion(g_.edgeRef(i).id, edgeLoad[i]);

    return Value(jsn::obj({
        {"ok", true},
        {"shortestPath", Value(jsn::obj({
            {"delivered", ok1}, {"failed", failed1},
            {"congested", (long long)congested1.size()},
            {"maxCongestion", maxCong1},
            {"requests", std::move(delivered1)},
            {"congestedEdges", std::move(congested1)},
        }))},
        {"congestionAware", Value(jsn::obj({
            {"delivered", ok2}, {"failed", failed2},
            {"congested", (long long)congested2.size()},
            {"maxCongestion", maxCong2},
            {"requests", std::move(delivered2)},
            {"congestedEdges", std::move(congested2)},
        }))},
        {"insight", "Shortest-path-first overloads a few bottleneck edges; "
                    "congestion-aware scoring spreads traffic (fewer blocked routes)."},
    }));
}

// ----------------------------------------------------------------------------
// dynamic rerouting
// ----------------------------------------------------------------------------
Value Session::evReroute(const Value& q) {
    std::string source = q.getStr("source"), target = q.getStr("target");
    int s = g_.nodeIndex(source), t = g_.nodeIndex(target);
    if (s < 0 || t < 0)
        return Value(jsn::obj({{"ok", false}, {"error", "source/target node not found"}}));
    Metric m = metricOfQuery(q);
    double w1 = q.getNum("w1", 1.0), w2 = q.getNum("w2", 1.0), w3 = q.getNum("w3", 1.0);
    bool keep = q.getBool("keep", true);
    Metric routeMetric = m == Metric::Bandwidth ? Metric::Weight : m;

    // old route on current graph
    RouteResult old = alg::dijkstra(g_, s, t, routeMetric, w1, w2, w3, false, 0);
    if (!old.found)
        return Value(jsn::obj({{"ok", false}, {"error", "no route currently exists"}}));
    // target distances on current graph (pre-failure) as admissible heuristic
    RouteResult oldTargetDist = m == Metric::Bandwidth ? RouteResult{}
                                                            : alg::dijkstraReverse(g_, t, m, w1, w2, w3);

    // apply requested failures
    Value failList = q["failures"];
    jsn::Array applied;
    for (auto& f : failList.arr) {
        if (f.getStr("kind") == "edge") {
            std::string a = f.getStr("from"), b = f.getStr("to");
            for (int64_t eid : resolveEdgeIds(f)) {
                g_.setEdgeFailed(eid, true);
                const Edge* e = g_.edgeById(eid);
                if (e && e->from == a) applied.push_back(Value(jsn::obj(
                    {{"kind", "edge"}, {"from", a}, {"to", b}, {"id", eid}})));
            }
        } else if (f.getStr("kind") == "node") {
            std::string id = f.getStr("id");
            g_.setNodeFailed(id, true);
            applied.push_back(Value(jsn::obj({{"kind", "node"}, {"id", id}})));
        }
    }

    // detect invalidation
    std::vector<char> nodeOk(g_.nodeCount(), 1);
    for (int i = 0; i < g_.nodeCount(); ++i)
        if (g_.node(i).failed) nodeOk[i] = 0;
    std::set<int64_t> failedEdgeIdSet;
    for (auto& e : g_.edges())
        if (e.failed) failedEdgeIdSet.insert(e.id);

    bool invalidated = false;
    std::string reason;
    for (size_t i = 0; i < old.pathIdx.size(); ++i) {
        if (!nodeOk[old.pathIdx[i]]) { invalidated = true; reason = "node " + g_.node(old.pathIdx[i]).id + " failed"; break; }
    }
    if (!invalidated)
        for (int64_t eid : old.pathEdges)
            if (failedEdgeIdSet.count(eid)) { invalidated = true; reason = "edge failed"; break; }

    if (!invalidated) {
        return Value(jsn::obj({
            {"ok", true},
            {"invalidated", false},
            {"oldPath", idsOf(g_, old.pathIdx)},
            {"oldCost", old.cost},
            {"timeMs", old.timeMs},
            {"failures", std::move(applied)},
            {"message", "Route unaffected by the applied changes."},
        }));
    }

    // new route: full recompute
    RouteResult nw = alg::dijkstra(g_, s, t, routeMetric, w1, w2, w3, false, 0);
    double fullTime = nw.timeMs;

    // optimized reroute: A* seeded with stale, admissible target distances
    double optTime = -1;
    bool optFound = false;
    double optCost = 0;
    std::vector<int> optPath;
    if (m != Metric::Bandwidth && !oldTargetDist.dist.empty()) {
        // We reuse the oh-cost heuristic by running A* where heuristic(v)=oldDistToTarget(v)
        // via a variant that accepts an external heuristic. Reuse aStar with a scaled
        // euclidean is not the same, so inline a focused A* here.
        auto t0 = std::chrono::steady_clock::now();
        RouteResult ar = alg::aStarHeuristic(g_, s, t, m, w1, w2, w3,
                                                  oldTargetDist.dist);
        auto t1 = std::chrono::steady_clock::now();
        optTime = std::chrono::duration<double, std::milli>(t1 - t0).count();
        optFound = ar.found;
        optCost = ar.cost;
        optPath = ar.pathIdx;
    }
    (void)keep;

    double addCost = nw.found ? nw.cost - old.cost : -1;
    jsn::Object out = {
        {"ok", true},
        {"invalidated", true},
        {"reason", reason},
        {"oldPath", idsOf(g_, old.pathIdx)},
        {"oldCost", old.cost},
        {"oldTimeMs", old.timeMs},
        {"newPath", nw.found ? idsOf(g_, nw.pathIdx) : Value(jsn::Array{})},
        {"newCost", nw.found ? nw.cost : Value(-1.0)},
        {"additionalCost", addCost},
        {"reroutingTimeMs", nw.timeMs},
        {"fullRecomputeMs", fullTime},
        {"optimizedMs", optTime >= 0 ? Value(optTime) : Value("n/a (bandwidth metric)")},
        {"optimizedFound", optFound},
        {"optimizedCost", optCost},
        {"optimizedPath", [&]() {
            jsn::Array oa;
            for (int x : optPath) oa.push_back(g_.node(x).id);
            return Value(std::move(oa));
        }()},
        {"failures", std::move(applied)},
        {"note", "Optimized reroute = A* using the *previous* distances-to-target "
                 "as an admissible heuristic. Because an edge removal can only "
                 "increase shortest distances, those stale distances remain a "
                 "lower bound, so the result is exact and typically explores "
                 "only the affected region instead of the whole graph."},
    };
    return Value(std::move(out));
}

// ----------------------------------------------------------------------------
// robustness
// ----------------------------------------------------------------------------
Value Session::evRobustness(const Value& q) {
    int V = g_.nodeCount();
    int activeV = 0, activeE = 0;
    double sumDeg = 0;
    int maxDeg = 0;
    for (int i = 0; i < V; ++i) {
        if (g_.node(i).failed) continue;
        ++activeV;
        int d = g_.degree(i);
        sumDeg += d;
        maxDeg = std::max(maxDeg, d);
    }
    for (auto& e : g_.edges()) if (g_.edgeActive(e)) ++activeE;

    auto tr = alg::tarjan(g_);
    auto comps = alg::connectedComponents(g_);

    double density = activeV > 1 ? 2.0 * activeE / (double)(activeV * (activeV - 1)) : 0.0;

    // reachability + path redundancy sampling
    long long reachable = 0, pairs = 0, redundancySum = 0, kspPairs = 0;
    std::vector<int> idxs;
    for (int i = 0; i < V; ++i) if (!g_.node(i).failed) idxs.push_back(i);
    long long sampleCap = idxs.size() > 250 ? 250 : (long long)idxs.size();
    std::mt19937 rng(1234);
    for (long long k = 0; k < sampleCap && (long long)idxs.size() > 1; ++k) {
        int a = idxs[rng() % idxs.size()];
        int b = idxs[rng() % idxs.size()];
        if (a == b) continue;
        pairs++;
        RouteResult r = alg::dijkstra(g_, a, b, Metric::Weight, 1, 1, 1, false, 0);
        if (r.found) {
            reachable++;
            double tms = 0;
            auto ksp = alg::kShortestPaths(g_, a, b, Metric::Weight, 1, 1, 1, 4, tms);
            redundancySum += (long long)ksp.size();
            kspPairs++;
        }
    }
    double redund = kspPairs > 0 ? (double)redundancySum / kspPairs : 0.0;

    return Value(jsn::obj({
        {"ok", true},
        {"nodes", (long long)activeV},
        {"edges", (long long)activeE},
        {"components", (long long)comps.size()},
        {"bridges", (long long)tr.bridges.size()},
        {"articulationPoints", (long long)tr.arts.size()},
        {"avgDegree", activeV ? sumDeg / activeV : 0},
        {"maxDegree", (long long)maxDeg},
        {"density", density},
        {"reachability", pairs ? (double)reachable / pairs : 0.0},
        {"pathRedundancy", redund},
        {"criticalEdges", [&]() {
            jsn::Array a;
            for (auto& b : tr.bridges) a.push_back(Value(jsn::obj({{"from", b.from}, {"to", b.to}})));
            return Value(std::move(a));
        }()},
        {"criticalNodes", [&]() {
            jsn::Array a;
            for (auto& p : tr.arts) a.push_back(Value(jsn::obj({{"node", p.node}})));
            return Value(std::move(a));
        }()},
    }));
}

// ----------------------------------------------------------------------------
// comparison / benchmarks
// ----------------------------------------------------------------------------
Value Session::evCompare(const Value& q) {
    std::string source = q.getStr("source"), target = q.getStr("target");
    int s = g_.nodeIndex(source), t = g_.nodeIndex(target);
    if (s < 0 || t < 0)
        return Value(jsn::obj({{"ok", false}, {"error", "source/target node not found"}}));
    Metric m = metricOfQuery(q);
    double w1 = q.getNum("w1", 1.0), w2 = q.getNum("w2", 1.0), w3 = q.getNum("w3", 1.0);
    double scale = q.getNum("heuristicScale", 1.0);

    RouteResult rD = alg::dijkstra(g_, s, t, m, w1, w2, w3, false, 0);
    RouteResult rA = alg::aStar(g_, s, t, m, w1, w2, w3, scale, false, 0);
    alg::BellmanResult rB = alg::bellmanFord(g_, s, t, m, w1, w2, w3);

    jsn::Array rows;
    rows.push_back(Value(jsn::obj({{"algo", "Dijkstra"},
                                  {"timeMs", rD.timeMs},
                                  {"nodesVisited", rD.nodesVisited},
                                  {"edgeRelaxations", rD.edgesRelaxed},
                                  {"cost", rD.found ? Value(rD.cost) : Value("no route")},
                                  {"found", rD.found}})));
    rows.push_back(Value(jsn::obj({{"algo", "A* (h=euclid)"},
                                  {"timeMs", rA.timeMs},
                                  {"nodesVisited", rA.nodesVisited},
                                  {"edgeRelaxations", rA.edgesRelaxed},
                                  {"cost", rA.found ? Value(rA.cost) : Value("no route")},
                                  {"found", rA.found}})));
    rows.push_back(Value(jsn::obj({{"algo", "Bellman-Ford"},
                                  {"timeMs", rB.timeMs},
                                  {"nodesVisited", (long long)g_.nodeCount()},
                                  {"edgeRelaxations", rB.edgesRelaxed},
                                  {"cost", rB.found ? Value(rB.cost) : Value("no route")},
                                  {"found", rB.found},
                                  {"negCycle", rB.negCycle}})));
    std::string insight;
    if (rD.found && rA.found)
        insight = rA.nodesVisited < rD.nodesVisited
                      ? "A* explored fewer nodes than Dijkstra here."
                      : "A* did not beat Dijkstra on this graph (heuristic/geometry mismatch).";
    else if (!rD.found)
        insight = "No path exists between these nodes.";
    return Value(jsn::obj({{"ok", true}, {"metric", metricName(m)}, {"table", std::move(rows)},
                          {"insight", insight}}));
}

Value Session::evStress(const Value& q) {
    long long nn = q.getInt("nodes", 10000);
    long long mm = q.getInt("edges", -1);
    bool dir = q.getBool("directed", false);
    unsigned seed = (unsigned)q.getInt("seed", 2024);
    nn = std::min<long long>(std::max<long long>(nn, 10), 200000);
    if (mm < 0) mm = nn * 4;

    // build a throwaway graph
    Graph sg;
    sg.setDirected(dir);
    std::mt19937 rng(seed);
    auto rw = [&]() { return 1 + (rng() % 100); };
    for (long long i = 0; i < nn; ++i)
        sg.addNode(std::to_string(i), (double)(rng() % 1000), (double)(rng() % 1000));
    std::set<std::pair<int, int>> used;
    auto tryAdd = [&](int a, int b) {
        if (a == b) return;
        if (dir) { if (!used.insert({a, b}).second) return; }
        else { if (!used.insert({a, b}).second || !used.insert({b, a}).second) return; }
        double w = rw();
        sg.addEdge(std::to_string(a), std::to_string(b), w, w / 100.0, 100, w / 10.0, dir);
    };
    long long added = 0;
    if (nn > 1) {
        for (long long i = 1; i < nn; ++i) { tryAdd((int)(i - 1), (int)i); ++added; }
    }
    long long attempts = 0;
    while (added < mm && attempts < mm * 20 + 100) {
        tryAdd((int)(rng() % nn), (int)(rng() % nn));
        ++added;
        ++attempts;
    }

    int s = 0, t = (int)(nn - 1);
    double tD = 0, tA = 0, tB = 0, tK = 0, tP = 0, tT = 0;
    long long nD = 0, eD = 0, nA = 0, eA = 0, eB = 0, eK = 0, eT = 0;
    {
        auto a = std::chrono::steady_clock::now();
        RouteResult r = alg::dijkstra(sg, s, t, Metric::Weight, 1, 1, 1, false, 0);
        auto b = std::chrono::steady_clock::now();
        tD = std::chrono::duration<double, std::milli>(b - a).count();
        nD = r.nodesVisited; eD = r.edgesRelaxed;
    }
    {
        auto a = std::chrono::steady_clock::now();
        RouteResult r = alg::aStar(sg, s, t, Metric::Weight, 1, 1, 1, 1.0, false, 0);
        auto b = std::chrono::steady_clock::now();
        tA = std::chrono::duration<double, std::milli>(b - a).count();
        nA = r.nodesVisited; eA = r.edgesRelaxed;
    }
    {
        auto a = std::chrono::steady_clock::now();
        auto r = alg::bellmanFord(sg, s, t, Metric::Weight, 1, 1, 1);
        auto b = std::chrono::steady_clock::now();
        tB = std::chrono::duration<double, std::milli>(b - a).count();
        eB = r.edgesRelaxed;
    }
    {
        auto a = std::chrono::steady_clock::now();
        auto r = alg::kruskal(sg, false, 0);
        auto b = std::chrono::steady_clock::now();
        tK = std::chrono::duration<double, std::milli>(b - a).count();
        eK = r.edgesConsidered;
    }
    {
        auto a = std::chrono::steady_clock::now();
        auto r = alg::prim(sg, false, 0);
        auto b = std::chrono::steady_clock::now();
        tP = std::chrono::duration<double, std::milli>(b - a).count();
    }
    {
        auto a = std::chrono::steady_clock::now();
        auto r = alg::tarjan(sg, false, 0);
        auto b = std::chrono::steady_clock::now();
        tT = std::chrono::duration<double, std::milli>(b - a).count();
        eT = (long long)r.bridges.size();
    }
    // memory estimate (approx: struct sizes + adjacency ids)
    double memMB = (sg.nodeCount() * (32 + 16) + sg.edgeCount() * 96 +
                    (double)sg.nodeCount() * sg.edgeCount() / 1e6 * 8) /
                   1048576.0;

    jsn::Array rows;
    rows.push_back(Value(jsn::obj({{"algo", "Dijkstra"}, {"timeMs", tD}, {"nodes", nD}, {"edges", eD}})));
    rows.push_back(Value(jsn::obj({{"algo", "A*"}, {"timeMs", tA}, {"nodes", nA}, {"edges", eA}})));
    rows.push_back(Value(jsn::obj({{"algo", "Bellman-Ford"}, {"timeMs", tB}, {"nodes", (long long)nn}, {"edges", eB}})));
    rows.push_back(Value(jsn::obj({{"algo", "Kruskal"}, {"timeMs", tK}, {"nodes", (long long)nn}, {"edges", eK}})));
    rows.push_back(Value(jsn::obj({{"algo", "Prim"}, {"timeMs", tP}, {"nodes", (long long)nn}, {"edges", (long long)sg.edgeCount()}})));
    rows.push_back(Value(jsn::obj({{"algo", "Tarjan"}, {"timeMs", tT}, {"nodes", (long long)nn}, {"edges", eT}})));

    return Value(jsn::obj({
        {"ok", true},
        {"nodes", (long long)nn},
        {"edges", (long long)sg.edgeCount()},
        {"rows", std::move(rows)},
        {"memoryEstimateMB", memMB},
        {"note", "Times are real measurements for this process on this machine. "
                 "Large graphs use stats mode (no per-node rendering)."},
    }));
}

Value Session::evDynamicBench(const Value& q) {
    std::string source = q.getStr("source", ""), target = q.getStr("target", "");
    int s = g_.nodeIndex(source), t = g_.nodeIndex(target);
    if (s < 0 || t < 0) {
        // pick largest-component endpoints
        auto comps = alg::connectedComponents(g_);
        if (comps.empty()) return Value(jsn::obj({{"ok", false}, {"error", "graph empty"}}));
        auto& big = *std::max_element(comps.begin(), comps.end(), [](const auto& a, const auto& b) {
            return a.order() < b.order();
        });
        s = big.nodes.front(); t = big.nodes.back();
        source = g_.node(s).id; target = g_.node(t).id;
    }
    Metric m = metricOfQuery(q);
    double w1 = q.getNum("w1", 1.0), w2 = q.getNum("w2", 1.0), w3 = q.getNum("w3", 1.0);
    if (m == Metric::Bandwidth) m = Metric::Weight;

    // old distances (full)
    RouteResult old = alg::dijkstra(g_, s, t, m, w1, w2, w3, false, 0);
    if (!old.found) return Value(jsn::obj({{"ok", false}, {"error", "no route"}}));
    RouteResult tdist = alg::dijkstraReverse(g_, t, m, w1, w2, w3);
    double tFullCompute = old.timeMs + tdist.timeMs;

    // cause an increase change on or near the route
    // pick the middle edge of the old path to fail
    std::string failFrom, failTo;
    int64_t failEdge = -1;
    if (!old.pathEdges.empty()) {
        size_t mid = old.pathEdges.size() / 2;
        failEdge = old.pathEdges[mid];
        const Edge* e = g_.edgeById(failEdge);
        if (e) { failFrom = e->from; failTo = e->to; }
        g_.setEdgeFailed(failEdge, true);
    }

    // full recompute after
    RouteResult after = alg::dijkstra(g_, s, t, m, w1, w2, w3, false, 0);
    double fullAfter = after.timeMs;

    // optimized (seeded A*)
    double optMs = -1; bool optOk = false; double optCost = 0;
    algsalt:
    {
        auto t0 = std::chrono::steady_clock::now();
        RouteResult ar = alg::aStarHeuristic(g_, s, t, m, w1, w2, w3, tdist.dist);
        auto t1 = std::chrono::steady_clock::now();
        optMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        optOk = ar.found; optCost = ar.cost;
    }
    // restore
    if (failEdge >= 0) g_.setEdgeFailed(failEdge, false);

    return Value(jsn::obj({
        {"ok", true},
        {"source", source}, {"target", target},
        {"affected", jsn::obj({{"kind", "edge"}, {"from", failFrom}, {"to", failTo}})},
        {"oldCost", old.cost},
        {"newCostFull", after.found ? Value(after.cost) : Value("no route")},
        {"fullRecomputeMs", fullAfter},
        {"incrementalMs", optMs},
        {"optimizedExact", optOk && std::abs(optCost - after.cost) < 1e-9},
        {"note", "Incremental = A* seeded with stale admissible distances. "
                 "Exact only for increases (edge removal/weight-up) on the class "
                 "of single-change updates; NOT a general fully-dynamic engine."},
    }));
}

Value Session::evAnimate(const Value& q) {
    std::string algo = q.getStr("algo", "dijkstra");
    std::string source = q.getStr("source", ""), target = q.getStr("target", "");
    int s = g_.nodeIndex(source), t = g_.nodeIndex(target);
    Metric m = metricOfQuery(q);
    double w1 = q.getNum("w1", 1.0), w2 = q.getNum("w2", 1.0), w3 = q.getNum("w3", 1.0);
    double scale = q.getNum("heuristicScale", 1.0);
    size_t maxSteps = (size_t)q.getInt("maxSteps", 600);

    if (algo == "dijkstra") {
        if (s < 0 || t < 0) return Value(jsn::obj({{"ok", false}, {"error", "nodes missing"}}));
        RouteResult r = alg::dijkstra(g_, s, t, m, w1, w2, w3, true, maxSteps);
        return Value(routeJson(g_, r));
    }
    if (algo == "astar") {
        if (s < 0 || t < 0) return Value(jsn::obj({{"ok", false}, {"error", "nodes missing"}}));
        RouteResult r = alg::aStar(g_, s, t, m, w1, w2, w3, scale, true, maxSteps);
        return Value(routeJson(g_, r));
    }
    if (algo == "bfs" || algo == "dfs") {
        if (s < 0) return Value(jsn::obj({{"ok", false}, {"error", "source node missing"}}));
        RouteResult r = algo == "bfs" ? alg::bfs(g_, s, true, maxSteps)
                                           : alg::dfs(g_, s, true, maxSteps);
        jsn::Array order;
        for (int x : r.pathIdx) order.push_back(g_.node(x).id);
        return Value(jsn::obj({{"ok", true}, {"algo", algo},
                              {"order", std::move(order)},
                              {"steps", Value(r.stepsVec)},
                              {"truncated", r.truncated}}));
    }
    if (algo == "kruskal" || algo == "prim") {
        alg::MstResult res = algo == "prim" ? alg::prim(g_, true, maxSteps)
                                            : alg::kruskal(g_, true, maxSteps);
        jsn::Array edges;
        for (auto& e : res.edges)
            edges.push_back(Value(jsn::obj({{"from", e.from}, {"to", e.to}, {"weight", e.weight}})));
        return Value(jsn::obj({{"ok", true}, {"algo", algo},
                              {"totalWeight", res.totalWeight},
                              {"edges", std::move(edges)},
                              {"steps", Value(res.steps)},
                              {"truncated", res.truncated}}));
    }
    if (algo == "tarjan") {
        TarjanResult tr = alg::tarjan(g_, true, maxSteps);
        jsn::Array b;
        for (auto& x : tr.bridges) b.push_back(Value(jsn::obj({{"from", x.from}, {"to", x.to}})));
        return Value(jsn::obj({{"ok", true}, {"algo", "tarjan"},
                              {"bridges", std::move(b)},
                              {"steps", Value(tr.steps)},
                              {"truncated", tr.truncated}}));
    }
    return Value(jsn::obj({{"ok", false}, {"error", "unknown algo: " + algo}}));
}

// ----------------------------------------------------------------------------
// helpers
// ----------------------------------------------------------------------------
std::vector<int64_t> Session::resolveEdgeIds(const Value& q) {
    std::vector<int64_t> ids;
    if (q.getInt("edgeId", -1) >= 0) { ids.push_back(q.getInt("edgeId")); return ids; }
    std::string from = q.getStr("from"), to = q.getStr("to");
    if (from.empty() || to.empty()) return ids;
    for (auto& e : g_.edges())
        if (e.from == from && e.to == to) ids.push_back(e.id);
    return ids;
}

}  // namespace dsa::svc
