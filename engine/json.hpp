// Tiny self-contained JSON parser/writer used for the engine <-> frontend bridge.
// No external dependencies. Supports the subset we need: null, bool, number,
// string, array, object. Numbers are stored as double (ints formatted cleanly).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace jsn {

struct Value;
using Array = std::vector<Value>;
using Object = std::vector<std::pair<std::string, Value>>;

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type t = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    Array arr;
    Object obj;

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool v) : t(Type::Bool), b(v) {}
    // One templated constructor handles every integral type (int, long,
    // long long, int64_t, size_t) without the int/long/long long ambiguity
    // that GCC hits on LP64 systems. bool is kept explicit so it stays Bool.
    template <typename T,
              typename std::enable_if_t<std::is_integral_v<T> &&
                                            !std::is_same_v<T, bool>,
                                        int> = 0>
    Value(T v) : t(Type::Number), num((double)v) {}
    Value(double v) : t(Type::Number), num(v) {}
    Value(const char* v) : t(Type::String), str(v) {}
    Value(std::string v) : t(Type::String), str(std::move(v)) {}
    Value(Array v) : t(Type::Array), arr(std::move(v)) {}
    Value(Object v) : t(Type::Object), obj(std::move(v)) {}

    bool isNull() const { return t == Type::Null; }
    bool isBool() const { return t == Type::Bool; }
    bool isNumber() const { return t == Type::Number; }
    bool isString() const { return t == Type::String; }
    bool isArray() const { return t == Type::Array; }
    bool isObject() const { return t == Type::Object; }

    const Value& operator[](const std::string& key) const {
        static const Value empty;
        if (t != Type::Object) return empty;
        for (auto& kv : obj)
            if (kv.first == key) return kv.second;
        return empty;
    }

    // Get with default.
    bool getBool(const std::string& key, bool d = false) const {
        auto& v = (*this)[key];
        return v.isBool() ? v.b : d;
    }
    double getNum(const std::string& key, double d = 0.0) const {
        auto& v = (*this)[key];
        return v.isNumber() ? v.num : d;
    }
    long long getInt(const std::string& key, long long d = 0) const {
        auto& v = (*this)[key];
        return v.isNumber() ? (long long)v.num : d;
    }
    std::string getStr(const std::string& key, std::string d = "") const {
        auto& v = (*this)[key];
        return v.isString() ? v.str : d;
    }

    size_t size() const {
        if (t == Type::Array) return arr.size();
        if (t == Type::Object) return obj.size();
        if (t == Type::String) return str.size();
        return 0;
    }
};

struct ParseError : std::runtime_error {
    explicit ParseError(const std::string& m) : std::runtime_error(m) {}
};

namespace detail {
struct Parser {
    const std::string& s;
    size_t p = 0;

    void ws() {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) ++p;
    }
    char peek() {
        ws();
        if (p >= s.size()) throw ParseError("unexpected end of input");
        return s[p];
    }
    bool eat(char c) {
        ws();
        if (p < s.size() && s[p] == c) { ++p; return true; }
        return false;
    }
    void expect(char c) {
        ws();
        if (p >= s.size() || s[p] != c)
            throw ParseError(std::string("expected '") + c + "'");
        ++p;
    }
    void expectLit(const char* lit) {
        ws();
        size_t n = 0;
        while (lit[n]) {
            if (p + n >= s.size() || s[p + n] != lit[n])
                throw ParseError(std::string("expected literal ") + lit);
            ++n;
        }
        p += n;
    }
    std::string parseString() {
        expect('"');
        std::string out;
        while (p < s.size()) {
            char c = s[p++];
            if (c == '"') return out;
            if (c == '\\') {
                if (p >= s.size()) break;
                char e = s[p++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        // parse 4 hex digits
                        unsigned cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = s[p++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                        }
                        // minimal UTF-8 encode (assume BMP)
                        if (cp < 0x80) out += (char)cp;
                        else if (cp < 0x800) {
                            out += (char)(0xC0 | (cp >> 6));
                            out += (char)(0x80 | (cp & 0x3F));
                        } else {
                            out += (char)(0xE0 | (cp >> 12));
                            out += (char)(0x80 | ((cp >> 6) & 0x3F));
                            out += (char)(0x80 | (cp & 0x3F));
                        }
                        break;
                    }
                    default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        throw ParseError("unterminated string");
    }
    Value parseNumber() {
        ws();
        size_t start = p;
        if (p < s.size() && (s[p] == '-' || s[p] == '+')) ++p;
        bool isDouble = false;
        while (p < s.size() &&
               ((s[p] >= '0' && s[p] <= '9') || s[p] == '.' || s[p] == 'e' ||
                s[p] == 'E' || s[p] == '+' || s[p] == '-')) {
            if (s[p] == '.' || s[p] == 'e' || s[p] == 'E') isDouble = true;
            ++p;
        }
        std::string num = s.substr(start, p - start);
        if (isDouble) {
            return Value(strtod(num.c_str(), nullptr));
        }
        return Value((long long)strtoll(num.c_str(), nullptr, 10));
    }
    Value parseValue() {
        ws();
        if (p >= s.size()) throw ParseError("unexpected end");
        char c = s[p];
        switch (c) {
            case '{': {
                expect('{');
                Object o;
                ws();
                if (eat('}')) return Value(std::move(o));
                while (true) {
                    std::string key = parseString();
                    expect(':');
                    o.emplace_back(std::move(key), parseValue());
                    ws();
                    if (eat('}')) return Value(std::move(o));
                    expect(',');
                }
            }
            case '[': {
                expect('[');
                Array a;
                ws();
                if (eat(']')) return Value(std::move(a));
                while (true) {
                    a.push_back(parseValue());
                    ws();
                    if (eat(']')) return Value(std::move(a));
                    expect(',');
                }
            }
            case '"': return Value(parseString());
            case 't': expectLit("true"); return Value(true);
            case 'f': expectLit("false"); return Value(false);
            case 'n': expectLit("null"); return Value(nullptr);
            default: return parseNumber();
        }
    }
};

inline void stringify(const Value& v, std::string& out) {
    switch (v.t) {
        case Value::Type::Null: out += "null"; return;
        case Value::Type::Bool: out += v.b ? "true" : "false"; return;
        case Value::Type::Number: {
            double d = v.num;
            if (d == (long long)d && std::abs(d) < 9e15) {
                char buf[32];
                snprintf(buf, sizeof(buf), "%lld", (long long)d);
                out += buf;
            } else {
                char buf[64];
                snprintf(buf, sizeof(buf), "%.9g", d);
                out += buf;
            }
            return;
        }
        case Value::Type::String: {
            out += '"';
            for (char c : v.str) {
                switch (c) {
                    case '"': out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\n': out += "\\n"; break;
                    case '\r': out += "\\r"; break;
                    case '\t': out += "\\t"; break;
                    case '\b': out += "\\b"; break;
                    case '\f': out += "\\f"; break;
                    default:
                        if ((unsigned char)c < 0x20) {
                            char buf[8];
                            snprintf(buf, sizeof(buf), "\\u%04x", c);
                            out += buf;
                        } else {
                            out += c;
                        }
                }
            }
            out += '"';
            return;
        }
        case Value::Type::Array: {
            out += '[';
            for (size_t i = 0; i < v.arr.size(); ++i) {
                if (i) out += ',';
                stringify(v.arr[i], out);
            }
            out += ']';
            return;
        }
        case Value::Type::Object: {
            out += '{';
            for (size_t i = 0; i < v.obj.size(); ++i) {
                if (i) out += ',';
                out += '"';
                out += v.obj[i].first;
                out += "\":";
                stringify(v.obj[i].second, out);
            }
            out += '}';
            return;
        }
    }
}

}  // namespace detail

inline Value parse(const std::string& s) {
    detail::Parser p{s};
    Value v = p.parseValue();
    p.ws();
    if (p.p < s.size()) throw ParseError("trailing characters");
    return v;
}

inline std::string stringify(const Value& v) {
    std::string out;
    detail::stringify(v, out);
    return out;
}

inline Value obj(std::initializer_list<std::pair<std::string, Value>> il) {
    Object o(il);
    return Value(std::move(o));
}

inline Value arr(std::initializer_list<Value> il) {
    return Value(Array(il));
}

// Convenience accessors mirrored on raw Values.
inline const Value& field(const Value& v, const std::string& key) { return v[key]; }

}  // namespace jsn