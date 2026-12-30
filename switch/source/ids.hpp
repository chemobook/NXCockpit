// Parsing of SD / eMMC card identification (CID) and of names found on the SD card. No libnx here.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

struct CardId {
    int maker = -1;
    std::string name, serial, date;
};

static inline bool cidName(const uint8_t* p, int len, int step, std::string& out) {
    out.clear();
    for (int i = 0; i < len; i++) {
        uint8_t c = p[i * step];
        if (c && (c < 0x20 || c > 0x7e)) return false;
        if (c) out += (char)c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.size() >= 2;
}

// The system hands out the 16 bytes either in card order (manufacturer first) or as the controller's
// little-endian response registers (manufacturer at byte 14). The product name tells which it is.
static inline bool parseCid(const uint8_t c[16], bool mmc, CardId& out) {
    bool reg = c[15] == 0 && c[14] != 0;
    uint8_t b[16];  // card order, bytes 0..14 (the CRC byte is not used)
    for (int i = 0; i < 15; i++) b[i] = reg ? c[14 - i] : c[i];
    char t[24];
    if (!cidName(b + 3, mmc ? 6 : 5, 1, out.name)) return false;
    out.maker = b[0];
    const uint8_t* sn = b + (mmc ? 10 : 9);
    snprintf(t, sizeof t, "%02X%02X%02X%02X", sn[0], sn[1], sn[2], sn[3]);
    out.serial = t;
    int month, year;
    if (mmc) {
        month = b[14] >> 4;
        year = 1997 + (b[14] & 15);
        if (year < 2010) year += 16;  // eMMC 4.41 and newer count from 2013
    } else {
        year = 2000 + (((b[13] & 15) << 4) | (b[14] >> 4));
        month = b[14] & 15;
    }
    if (month >= 1 && month <= 12) { snprintf(t, sizeof t, "%02d.%d", month, year); out.date = t; }
    return true;
}

static inline const char* cardMaker(int id, bool mmc) {
    if (mmc) return id == 0x15 ? "Samsung" : id == 0x90 ? "SK Hynix" : id == 0x11 ? "Toshiba / Kioxia" : id == 0x45 ? "SanDisk" : nullptr;
    switch (id) {
        case 0x01: return "Panasonic";
        case 0x02: return "Toshiba / Kioxia";
        case 0x03: return "SanDisk";
        case 0x1b: return "Samsung";
        case 0x1d: return "ADATA";
        case 0x27: return "Phison";
        case 0x28: return "Lexar";
        case 0x41: return "Kingston";
        case 0x74: return "Transcend";
        case 0x9f: return "Kingston";
        default: return nullptr;
    }
}

// "XKW10000000000_PRODINFO.bin" or "..._PRODINFO_1A2B3C4D.bin" -> the serial; anything else -> "".
static inline std::string serialFromBackupName(const std::string& f) {
    size_t at = f.find("_PRODINFO");
    if (at == std::string::npos || at < 10 || at > 18 || f[0] != 'X' || f.compare(0, 9, "XAW000000") == 0) return "";
    for (size_t i = 0; i < at; i++)
        if (!((f[i] >= 'A' && f[i] <= 'Z') || (f[i] >= '0' && f[i] <= '9'))) return "";
    std::string rest = f.substr(at + 9);
    if (rest != ".bin" && !(rest.size() == 13 && rest[0] == '_' && rest.compare(9, 4, ".bin") == 0)) return "";
    return f.substr(0, at);
}

// LCD vendor word of the calibration data -> panel name, as hekate reads it.
static inline const char* panelName(uint32_t v) {
    switch ((v & 0xff) << 8 | (v & 0xff0000) >> 16) {
        case 0x0910: return "JDI LAM062M109A";
        case 0x2610: return "JDI LPM062M326A";
        case 0x0F20: return "InnoLux P062CCA-AZX";
        case 0x0F30: return "AUO A062TAN0X";
        case 0x1020: return "InnoLux 2J055IA-27A";
        case 0x1030: return "AUO A055TAN0X";
        case 0x1040: return "Sharp LQ055T1SW10";
        case 0x2050: return "Samsung AMS699VC01";
        default: return nullptr;
    }
}

// The version stamp of a hekate payload (8 bytes at 0x118: "..CTC.." magic, then "655x").
static inline std::string hekateVersion(const uint8_t* b) {
    bool magic = false;
    for (int i = 0; i < 2; i++) magic = magic || (b[i] == 'C' && b[i + 1] == 'T' && b[i + 2] == 'C');
    if (!magic) return "";
    for (int i = 4; i < 7; i++) if (b[i] < '0' || b[i] > '9') return "";
    return std::string() + (char)b[4] + '.' + (char)b[5] + '.' + (char)b[6];
}
