// Tiny JSON writer and a strict reader, enough for the swmon protocol.
#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

class JsonW {
public:
    std::string s;
    JsonW& obj() { sep(); s += '{'; comma_ = false; return *this; }
    JsonW& end() { s += '}'; comma_ = true; return *this; }
    JsonW& arr() { sep(); s += '['; comma_ = false; return *this; }
    JsonW& endArr() { s += ']'; comma_ = true; return *this; }
    JsonW& key(const char* k) { sep(); str_(k); s += ':'; afterKey_ = true; return *this; }
    JsonW& str(const std::string& v) { sep(); str_(v.c_str()); return *this; }
    JsonW& num(int64_t v) { sep(); s += std::to_string(v); return *this; }
    JsonW& unum(uint64_t v) { sep(); s += std::to_string(v); return *this; }
    JsonW& fnum(float v, int decimals = 1) {
        sep(); char b[32]; snprintf(b, sizeof b, "%.*f", decimals, (double)v); s += b; return *this;
    }
    JsonW& boolean(bool v) { sep(); s += v ? "true" : "false"; return *this; }
    JsonW& null() { sep(); s += "null"; return *this; }
    JsonW& hex16(uint64_t v) { char b[20]; snprintf(b, sizeof b, "%016llX", (unsigned long long)v); return str(b); }
    // helpers for "key": value with null for unknown
    JsonW& kv(const char* k, const std::string& v) { return key(k).str(v); }
    JsonW& kvi(const char* k, int64_t v) { return key(k).num(v); }
    JsonW& kviOrNull(const char* k, int64_t v, bool ok) { key(k); return ok ? num(v) : null(); }
    JsonW& kvfOrNull(const char* k, float v, bool ok, int d = 1) { key(k); return ok ? fnum(v, d) : null(); }
    JsonW& kvb(const char* k, bool v) { return key(k).boolean(v); }

private:
    bool comma_ = false, afterKey_ = false;
    void sep() {
        if (afterKey_) { afterKey_ = false; comma_ = true; return; }
        if (comma_) s += ',';
        comma_ = true;
    }
    void str_(const char* p) {
        s += '"';
        for (; *p; ++p) {
            unsigned char c = (unsigned char)*p;
            if (c == '"' || c == '\\') { s += '\\'; s += (char)c; }
            else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); s += b; }
            else s += (char)c;
        }
        s += '"';
    }
};

// Reader for request bodies. The whole text has to be one correct JSON object, otherwise nothing is
// read from it, and keys are looked up only at the top level (not inside strings or nested objects).
namespace jsonread {

constexpr int kMaxDepth = 16;

inline void space(const char*& p) { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p; }
inline bool digit(char c) { return c >= '0' && c <= '9'; }

inline bool hex4(const char*& p, uint32_t& out) {
    out = 0;
    for (int i = 0; i < 4; i++, ++p) {
        char c = *p;
        int d = digit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        out = out * 16 + d;
    }
    return true;
}

inline void utf8(std::string& s, uint32_t c) {
    if (c < 0x80) { s += (char)c; return; }
    if (c < 0x800) s += (char)(0xC0 | (c >> 6));
    else {
        if (c < 0x10000) s += (char)(0xE0 | (c >> 12));
        else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 63)); }
        s += (char)(0x80 | ((c >> 6) & 63));
    }
    s += (char)(0x80 | (c & 63));
}

// p is at the opening quote; out, if given, receives the decoded text
inline bool string(const char*& p, std::string* out) {
    if (*p != '"') return false;
    for (++p; *p != '"';) {
        unsigned char c = (unsigned char)*p++;
        if (c < 0x20) return false;  // also the end of the text
        if (c != '\\') { if (out) *out += (char)c; continue; }
        char e = *p++;
        uint32_t u;
        switch (e) {
            case '"': case '\\': case '/': u = e; break;
            case 'b': u = '\b'; break;
            case 'f': u = '\f'; break;
            case 'n': u = '\n'; break;
            case 'r': u = '\r'; break;
            case 't': u = '\t'; break;
            case 'u': {
                if (!hex4(p, u) || !u) return false;
                if (u >= 0xDC00 && u <= 0xDFFF) return false;
                if (u >= 0xD800 && u <= 0xDBFF) {
                    uint32_t low;
                    if (p[0] != '\\' || p[1] != 'u') return false;
                    p += 2;
                    if (!hex4(p, low) || low < 0xDC00 || low > 0xDFFF) return false;
                    u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                }
                break;
            }
            default: return false;
        }
        if (out) utf8(*out, u);
    }
    ++p;
    return true;
}

inline bool number(const char*& p) {
    if (*p == '-') ++p;
    if (!digit(*p)) return false;
    if (*p == '0') ++p; else while (digit(*p)) ++p;
    if (*p == '.') { if (!digit(*++p)) return false; while (digit(*p)) ++p; }
    if (*p == 'e' || *p == 'E') {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        if (!digit(*p)) return false;
        while (digit(*p)) ++p;
    }
    return true;
}

// One value. For an object, `find` asks where the value of that key starts. Repeated keys are refused.
inline bool value(const char*& p, int depth, const char* find = nullptr, const char** found = nullptr) {
    if (*p == '"') return string(p, nullptr);
    if (*p == '-' || digit(*p)) return number(p);
    for (const char* word : {"true", "false", "null"})
        if (!strncmp(p, word, strlen(word))) { p += strlen(word); return true; }
    bool obj = *p == '{';
    if ((!obj && *p != '[') || depth >= kMaxDepth) return false;
    char close = obj ? '}' : ']';
    ++p; space(p);
    if (*p == close) { ++p; return true; }
    std::string keys = "\n";  // no key can hold a raw newline unescaped, so it separates them
    for (;;) {
        std::string key;
        if (obj) {
            if (!string(p, &key)) return false;
            std::string mark;
            for (char c : key) mark += c == '\n' ? std::string("\\n") : std::string(1, c);
            if (keys.find("\n" + mark + "\n") != std::string::npos) return false;
            keys += mark + "\n";
            space(p);
            if (*p++ != ':') return false;
            space(p);
            if (find && found && key == find) *found = p;
        }
        if (!value(p, depth + 1)) return false;
        space(p);
        if (*p == close) { ++p; return true; }
        if (*p++ != ',') return false;
        space(p);
    }
}

inline bool document(const std::string& body, const char* find, const char** found) {
    const char* p = body.c_str();
    space(p);
    if (*p != '{' || !value(p, 0, find, found)) return false;
    space(p);
    return p == body.c_str() + body.size();  // nothing after it, no zero bytes inside
}

}  // namespace jsonread

inline bool jsonValid(const std::string& body) { return jsonread::document(body, nullptr, nullptr); }

// Where the value of a top-level key starts; nullptr if the key is absent or the text is not valid.
inline const char* jsonFind(const std::string& body, const char* key) {
    const char* v = nullptr;
    return jsonread::document(body, key, &v) ? v : nullptr;
}
inline bool jsonInt(const std::string& body, const char* key, int64_t& out) {
    const char* v = jsonFind(body, key);
    if (!v || !(*v == '-' || jsonread::digit(*v))) return false;
    char* e;
    errno = 0;
    long long x = strtoll(v, &e, 10);
    if (errno == ERANGE || *e == '.' || *e == 'e' || *e == 'E') return false;  // integers only
    out = x; return true;
}
inline bool jsonBool(const std::string& body, const char* key, bool& out) {
    const char* v = jsonFind(body, key);
    if (!v || (*v != 't' && *v != 'f')) return false;
    out = *v == 't';
    return true;
}
inline bool jsonStr(const std::string& body, const char* key, std::string& out, size_t maxLen = 64) {
    const char* v = jsonFind(body, key);
    std::string s;
    if (!v || !jsonread::string(v, &s)) return false;
    if (s.size() > maxLen) {
        size_t n = maxLen;
        while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;  // do not cut a letter in half
        s.resize(n);
    }
    out = s;
    return true;
}
