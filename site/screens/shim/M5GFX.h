// Records the firmware's draw calls instead of drawing pixels.
#include <cstdarg>
#include <cstddef>
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <map>
#include <algorithm>
enum class textdatum_t { top_left, top_center, top_right, bottom_left, bottom_center, baseline_left, baseline_center, baseline_right };
namespace lgfx {
struct PointerWrapper { const uint8_t* p = nullptr; void set(const uint8_t* d, size_t) { p = d; } };
struct VLWfont {
    const uint8_t* p = nullptr; std::map<uint32_t, int> adv; int asc = 0, desc = 0;
    static int32_t be(const uint8_t* q) { return (int32_t)((uint32_t)q[0] << 24 | q[1] << 16 | q[2] << 8 | q[3]); }
    bool loadFont(PointerWrapper* w) {
        p = w->p; int n = be(p); asc = be(p + 16); desc = be(p + 20);
        for (int i = 0; i < n; i++) {
            const uint8_t* g = p + 24 + i * 28; int h = be(g + 4), dy = be(g + 16);
            adv[be(g)] = be(g + 12); asc = std::max(asc, dy); desc = std::max(desc, h - dy);
        }
        return true;
    }
    int size() const { return be(p + 8); }
};
}
struct M5Canvas {
    const lgfx::VLWfont* font = nullptr; uint32_t color = 0; textdatum_t datum = textdatum_t::top_left; std::string out;
    void add(const char* fmt, ...) __attribute__((format(printf, 2, 3))) { char b[256]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a); out += b; out += '\n'; }
    void setFont(const lgfx::VLWfont* f) { font = f; }
    void setTextColor(uint32_t c) { color = c; }
    void setTextDatum(textdatum_t d) { datum = d; }
    static uint32_t next(const char*& s) {
        uint8_t c = *s++; int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3; uint32_t u = c & (n ? (0x3F >> n) : 0x7F);
        while (n--) u = (u << 6) | (*s++ & 0x3F);
        return u;
    }
    int textWidth(const char* s) const { int w = 0; while (*s) { auto it = font->adv.find(next(s)); if (it != font->adv.end()) w += it->second; } return w; }
    void drawString(const char* s, int x, int y) {
        int w = textWidth(s), h = font->asc + font->desc;
        if (datum == textdatum_t::top_center || datum == textdatum_t::bottom_center) x -= w / 2;
        if (datum == textdatum_t::baseline_center) x -= w / 2;
        if (datum == textdatum_t::top_right || datum == textdatum_t::baseline_right) x -= w;
        if (datum == textdatum_t::baseline_left || datum == textdatum_t::baseline_center || datum == textdatum_t::baseline_right) y -= font->asc;
        if (datum == textdatum_t::bottom_left || datum == textdatum_t::bottom_center) y -= h;
        std::string t = "text " + std::to_string(x) + " " + std::to_string(y + font->asc) + " " + std::to_string(color) + " " + std::to_string(font->size()) + " " + std::to_string(font->adv.count('a') ? font->adv.at('a') : 0) + " " + s;
        out += t + "\n";
    }
    void fillScreen(uint32_t c) { out.clear(); fillRect(0, 0, 240, 135, c); }
    void setClipRect(int, int, int, int) {}  // the site screens hold no text long enough to scroll
    void clearClipRect() {}
    void fillRect(int x, int y, int w, int h, uint32_t c) { add("rect %d %d %d %d %u 0", x, y, w, h, c); }
    void fillRoundRect(int x, int y, int w, int h, int r, uint32_t c) { add("rect %d %d %d %d %u %d", x, y, w, h, c, r); }
    void drawRect(int x, int y, int w, int h, uint32_t c) { add("frame %d %d %d %d %u", x, y, w, h, c); }
    void drawRoundRect(int x, int y, int w, int h, int r, uint32_t c) { add("frame %d %d %d %d %u %d", x, y, w, h, c, r); }
    void fillTriangle(int a, int b, int c, int d, int e, int f, uint32_t col) { add("tri %d %d %d %d %d %d %u", a, b, c, d, e, f, col); }
    void drawFastHLine(int x, int y, int w, uint32_t c) { add("rect %d %d %d 1 %u 0", x, y, w, c); }
    void drawFastVLine(int x, int y, int h, uint32_t c) { add("rect %d %d 1 %d %u 0", x, y, h, c); }
    void drawLine(int a, int b, int c, int d, uint32_t col) { add("line %d %d %d %d %u", a, b, c, d, col); }
    void drawPixel(int x, int y, uint32_t c) { add("rect %d %d 1 1 %u 0", x, y, c); }
    void fillSmoothCircle(int x, int y, int r, uint32_t c) { add("circle %d %d %d %u", x, y, r, c); }
};
