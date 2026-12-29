// Tiny JSON writer and a flat-object reader, enough for the swmon protocol.
#pragma once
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

// Reads "key": value from a flat JSON object. Good enough for request bodies we define.
// Returns false if the key is absent or has the wrong type.
inline const char* jsonFind(const std::string& body, const char* key) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = 0;
    while ((p = body.find(pat, p)) != std::string::npos) {
        size_t q = p + pat.size();
        while (q < body.size() && (body[q] == ' ' || body[q] == '\t' || body[q] == '\n' || body[q] == '\r')) q++;
        if (q < body.size() && body[q] == ':') {
            q++;
            while (q < body.size() && (body[q] == ' ' || body[q] == '\t' || body[q] == '\n' || body[q] == '\r')) q++;
            return body.c_str() + q;
        }
        p = q;
    }
    return nullptr;
}
inline bool jsonInt(const std::string& body, const char* key, int64_t& out) {
    const char* v = jsonFind(body, key);
    if (!v || !(*v == '-' || (*v >= '0' && *v <= '9'))) return false;
    char* e; long long x = strtoll(v, &e, 10);
    if (*e == '.' || *e == 'e' || *e == 'E') return false;  // integers only
    out = x; return true;
}
inline bool jsonBool(const std::string& body, const char* key, bool& out) {
    const char* v = jsonFind(body, key);
    if (!v) return false;
    if (strncmp(v, "true", 4) == 0) { out = true; return true; }
    if (strncmp(v, "false", 5) == 0) { out = false; return true; }
    return false;
}
inline bool jsonStr(const std::string& body, const char* key, std::string& out, size_t maxLen = 64) {
    const char* v = jsonFind(body, key);
    if (!v || *v != '"') return false;
    out.clear();
    for (++v; *v && *v != '"' && out.size() < maxLen; ++v) {
        if (*v == '\\' && v[1]) ++v;
        out += *v;
    }
    return true;
}
