#include "json.h"
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cctype>

namespace {
    struct P {
        const std::string& s;
        size_t i = 0;
        P(const std::string& t) : s(t) {}
        void Ws() {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        }
        bool Lit(const char* l) {
            size_t n = strlen(l);
            if (i + n <= s.size() && memcmp(s.data() + i, l, n) == 0) { i += n; return true; }
            return false;
        }
    };

    Json ParseValue(P& p, std::string* err, int depth);

    std::string ParseString(P& p, std::string* err) {
        if (p.i >= p.s.size() || p.s[p.i] != '"') { if (err) *err = "expected string"; return ""; }
        p.i++;
        std::string out;
        while (p.i < p.s.size()) {
            unsigned char c = (unsigned char)p.s[p.i];
            if (c == '"') { p.i++; return out; }
            if (c == '\\') {
                p.i++;
                if (p.i >= p.s.size()) break;
                char e = p.s[p.i++];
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
                    unsigned cp = 0;
                    if (p.i + 4 <= p.s.size()) {
                        for (int k = 0; k < 4; k++) {
                            char h = p.s[p.i + k];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                        }
                        p.i += 4;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF && p.i + 6 <= p.s.size() && p.s[p.i] == '\\' && p.s[p.i + 1] == 'u') {
                        unsigned lo = 0; p.i += 2;
                        for (int k = 0; k < 4; k++) {
                            char h = p.s[p.i + k];
                            lo <<= 4;
                            if (h >= '0' && h <= '9') lo |= (h - '0');
                            else if (h >= 'a' && h <= 'f') lo |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') lo |= (h - 'A' + 10);
                        }
                        p.i += 4;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    if (cp < 0x80) out += (char)cp;
                    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
                    else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
                    else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
                    break;
                }
                default: out += e; break;
                }
            } else {
                out += (char)c; p.i++;
            }
        }
        if (err) *err = "unterminated string";
        return out;
    }

    Json ParseValue(P& p, std::string* err, int depth) {
        Json v;
        if (depth > 200) { if (err) *err = "too deep"; return v; }
        p.Ws();
        if (p.i >= p.s.size()) { if (err) *err = "eof"; return v; }
        char c = p.s[p.i];
        if (c == '{') {
            v.type = Json::OBJ; p.i++; p.Ws();
            if (p.i < p.s.size() && p.s[p.i] == '}') { p.i++; return v; }
            for (;;) {
                p.Ws();
                std::string k = ParseString(p, err);
                p.Ws();
                if (p.i < p.s.size() && p.s[p.i] == ':') p.i++;
                Json val = ParseValue(p, err, depth + 1);
                v.obj.emplace_back(k, val);
                p.Ws();
                if (p.i < p.s.size() && p.s[p.i] == ',') { p.i++; continue; }
                if (p.i < p.s.size() && p.s[p.i] == '}') p.i++;
                break;
            }
        } else if (c == '[') {
            v.type = Json::ARR; p.i++; p.Ws();
            if (p.i < p.s.size() && p.s[p.i] == ']') { p.i++; return v; }
            for (;;) {
                v.arr.push_back(ParseValue(p, err, depth + 1));
                p.Ws();
                if (p.i < p.s.size() && p.s[p.i] == ',') { p.i++; continue; }
                if (p.i < p.s.size() && p.s[p.i] == ']') p.i++;
                break;
            }
        } else if (c == '"') {
            v.type = Json::STR; v.str = ParseString(p, err);
        } else if (c == 't') {
            if (p.Lit("true")) { v.type = Json::BOOL; v.b = true; } else { if (err) *err = "bad true"; }
        } else if (c == 'f') {
            if (p.Lit("false")) { v.type = Json::BOOL; v.b = false; } else { if (err) *err = "bad false"; }
        } else if (c == 'n') {
            if (p.Lit("null")) { v.type = Json::NUL; } else { if (err) *err = "bad null"; }
        } else {
            size_t st = p.i;
            if (p.i < p.s.size() && (p.s[p.i] == '-' || p.s[p.i] == '+')) p.i++;
            while (p.i < p.s.size() && (isdigit((unsigned char)p.s[p.i]) || p.s[p.i] == '.' || p.s[p.i] == 'e' || p.s[p.i] == 'E' ||
                ((p.s[p.i] == '+' || p.s[p.i] == '-') && (p.s[p.i - 1] == 'e' || p.s[p.i - 1] == 'E')))) p.i++;
            std::string t = p.s.substr(st, p.i - st);
            if (t.empty()) { if (err) *err = "bad number"; p.i++; return v; }
            v.type = Json::NUM; v.num = strtod(t.c_str(), nullptr);
        }
        return v;
    }
}

Json Json::Parse(const std::string& s, std::string* err) {
    P p(s);
    Json v = ParseValue(p, err, 0);
    return v;
}

// ----------------------------------------------------------------------
// JSON 序列化：与 Parse 配套，供设置 API / 插件导出数据使用。
// UTF-8 中文原样输出，只对控制字符和引号反斜杠做转义。
// ----------------------------------------------------------------------
static void StringifyInto(const Json& v, std::string& out, int indent, bool pretty) {
    auto nl = [&]() { if (pretty) { out += '\n'; out.append((size_t)indent * 2, ' '); } };
    switch (v.type) {
    case Json::NUL: out += "null"; break;
    case Json::BOOL: out += v.b ? "true" : "false"; break;
    case Json::NUM: {
        // 整数不带小数点，避免 5.0 这种输出
        double d = v.num;
        if (d == (double)(long long)d) out += std::to_string((long long)d);
        else { char buf[64]; snprintf(buf, sizeof(buf), "%.10g", d); out += buf; }
        break;
    }
    case Json::STR: {
        out += '"';
        for (unsigned char c : v.str) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", (unsigned)c); out += b; }
                else out += (char)c;
            }
        }
        out += '"';
        break;
    }
    case Json::ARR: {
        out += '[';
        for (size_t i = 0; i < v.arr.size(); i++) {
            if (i) out += ',';
            nl();
            StringifyInto(v.arr[i], out, indent + 1, pretty);
        }
        if (pretty && !v.arr.empty()) { out += '\n'; out.append((size_t)indent * 2, ' '); }
        out += ']';
        break;
    }
    case Json::OBJ: {
        out += '{';
        for (size_t i = 0; i < v.obj.size(); i++) {
            if (i) out += ',';
            nl();
            Json k; k.type = Json::STR; k.str = v.obj[i].first;
            StringifyInto(k, out, indent + 1, pretty);
            out += ':'; if (pretty) out += ' ';
            StringifyInto(v.obj[i].second, out, indent + 1, pretty);
        }
        if (pretty && !v.obj.empty()) { out += '\n'; out.append((size_t)indent * 2, ' '); }
        out += '}';
        break;
    }
    }
}

std::string Json::Stringify(const Json& v, bool pretty) {
    std::string out;
    StringifyInto(v, out, 0, pretty);
    return out;
}
