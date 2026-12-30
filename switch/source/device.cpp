// Serial numbers, addresses and card identity for GET /api/v1/device. Every service is opened for
// the one read and closed again, so nothing extra is held when the console sleeps or restarts.
#include "core.hpp"
#include "ids.hpp"

#include <switch.h>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

namespace {

std::string hex(const uint8_t* p, size_t n, const char* sep = "") {
    std::string s;
    char t[4];
    for (size_t i = 0; i < n; i++) {
        snprintf(t, sizeof t, "%02X", p[i]);
        if (i) s += sep;
        s += t;
    }
    return s;
}
std::string text(const char* p, size_t max) {
    std::string s(p, strnlen(p, max));
    for (char c : s) if ((uint8_t)c < 0x20 || c == 0x7f) return "";
    return s;
}
std::string num(long long v) { return std::to_string(v); }

// Factory calibration data. Atmosphere keeps its own copy on the SD card (the real serial is in it
// even when cal0blank hides it from the system). A copy is used only if it is this console's: its
// Wi-Fi address has to match, a card can travel between consoles. Only the fields named here are
// read: the file also holds keys and certificates, and none of those leave the card.
struct Factory {
    std::string serial;
    DevSection sec;
};

std::string readAt(FILE* f, long off, size_t n) {
    std::string b(n, '\0');
    if (fseek(f, off, SEEK_SET) || fread(&b[0], 1, n, f) != n) return "";
    return b;
}

Factory readFactory(const uint8_t* mac) {
    static const char* kDir = "/atmosphere/automatic_backups";
    Factory out;
    out.sec.id = "factory";
    DIR* d = opendir(kDir);
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        std::string sn = serialFromBackupName(e->d_name);
        if (sn.empty()) continue;
        FILE* f = fopen((std::string(kDir) + "/" + e->d_name).c_str(), "rb");
        if (!f) continue;
        std::string m = readAt(f, 0x210, 6);
        if (readAt(f, 0, 4) != "CAL0" || !mac || m.empty() || memcmp(m.data(), mac, 6)) { fclose(f); continue; }
        out.serial = sn;
        auto word = [&](long off) {
            std::string b = readAt(f, off, 4);
            uint32_t v = 0;
            if (!b.empty()) memcpy(&v, b.data(), 4);
            return v;
        };
        auto str = [&](long off, size_t n) { std::string b = readAt(f, off, n); return text(b.c_str(), b.size()); };
        auto byte = [&](long off) { std::string b = readAt(f, off, 1); return b.empty() ? std::string() : "0x" + hex((const uint8_t*)b.data(), 1); };
        auto word16 = [&](long off) { return num(word(off) & 0xffff); };
        auto hex32 = [&](long off) { char t[12]; uint32_t v = word(off); if (!v || v == 0xffffffffu) return std::string(); snprintf(t, sizeof t, "0x%X", v); return std::string(t); };
        out.sec.add("config_id", str(0x40, 0x1e));
        out.sec.add("cal_version", num(word(0x04)));
        out.sec.add("cal_updates", word16(0x0e));
        out.sec.add("product_code", hex32(0x3740));
        out.sec.add("region_code", hex32(0x3510));
        out.sec.add("color_code", hex32(0x4330));
        out.sec.add("body_color", hex32(0x4240));
        out.sec.add("bezel_color", hex32(0x4230));
        out.sec.add("battery_ver", byte(0x4310));
        out.sec.add("usbc_ver", byte(0x4210));
        out.sec.add("touch_vendor", byte(0x4320));
        out.sec.add("imu_type", byte(0x42f0));
        out.sec.add("imu_mount", byte(0x4340));
        out.sec.add("stick_l", byte(0x4270));
        out.sec.add("stick_r", byte(0x42b0));
        fclose(f);
        break;
    }
    closedir(d);
    return out;
}

// What is installed, as far as the SD card tells.
DevSection software() {
    DevSection s;
    s.id = "software";
    if (FILE* f = fopen("/bootloader/update.bin", "rb")) {
        std::string b = readAt(f, 0x118, 8);
        if (!b.empty()) s.add("hekate", hekateVersion((const uint8_t*)b.data()));
        fclose(f);
    }
    if (FILE* f = fopen("/emummc/emummc.ini", "r")) {
        char line[200];
        while (fgets(line, sizeof line, f)) {
            std::string l = line;
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            if (l.compare(0, 5, "path=") == 0) s.add("emummc_path", l.substr(5));
        }
        fclose(f);
    }
    // Background programs that start with the console: folder names, or the name the folder gives itself.
    std::string mods;
    int count = 0;
    if (DIR* d = opendir("/atmosphere/contents")) {
        while (dirent* e = readdir(d)) {
            std::string dir = std::string("/atmosphere/contents/") + e->d_name;
            struct stat st;
            if (stat((dir + "/flags/boot2.flag").c_str(), &st)) continue;
            std::string name = e->d_name;
            if (FILE* f = fopen((dir + "/toolbox.json").c_str(), "r")) {
                char b[512] = {};
                size_t n = fread(b, 1, sizeof b - 1, f);
                fclose(f);
                std::string j(b, n);
                size_t a = j.find("\"name\""), q = a == std::string::npos ? a : j.find('"', j.find(':', a) + 1);
                size_t z = q == std::string::npos ? q : j.find('"', q + 1);
                if (z != std::string::npos) name = j.substr(q + 1, z - q - 1) + " (" + name + ")";
            }
            if (count++ < 24) mods += (mods.empty() ? "" : ", ") + name;
        }
        closedir(d);
    }
    s.add("modules", mods);
    // Crash and fatal error reports: how many, and the newest ones by name (it starts with the time).
    static const char* kReports[][2] = {{"fatal_count", "/atmosphere/fatal_reports"}, {"crash_count", "/atmosphere/crash_reports"}};
    for (auto& r : kReports) {
        DIR* d = opendir(r[1]);
        if (!d) continue;
        int n = 0;
        std::string newest;
        while (dirent* e = readdir(d)) {
            std::string name = e->d_name;
            if (name.size() < 4 || name.compare(name.size() - 4, 4, ".log")) continue;
            n++;
            if (name > newest) newest = name;
        }
        closedir(d);
        s.add(r[0], num(n));
        if (!newest.empty()) s.add(strcmp(r[0], "fatal_count") ? "crash_last" : "fatal_last", newest.substr(0, newest.size() - 4));
    }
    return s;
}

DevSection console(bool docked, DevSection& factory) {
    DevSection s;
    s.id = "console";
    uint8_t mac[6] = {};
    bool hasMac = false;
    std::string bt, devId;
    if (R_SUCCEEDED(setcalInitialize())) {
        SetCalMacAddress m = {};
        if (R_SUCCEEDED(setcalGetWirelessLanMacAddress(&m))) { memcpy(mac, m.addr, 6); hasMac = true; }
        SetCalBdAddress b = {};
        if (R_SUCCEEDED(setcalGetBdAddress(&b))) bt = hex(b.bd_addr, 6, ":");
        u64 id = 0;
        if (R_SUCCEEDED(setcalGetDeviceId(&id))) { char t[20]; snprintf(t, sizeof t, "%016llX", (unsigned long long)id); devId = t; }
        setcalExit();
    }
    Factory cal = readFactory(hasMac ? mac : nullptr);
    factory = cal.sec;
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysSerialNumber sn = {};
        std::string serial;
        if (R_SUCCEEDED(setsysGetSerialNumber(&sn))) serial = text(sn.number, sizeof sn.number);
        if (serial.empty() || serial.compare(0, 9, "XAW000000") == 0) {
            s.add("serial", cal.serial);
            s.add("serial_system", serial);
        } else {
            s.add("serial", serial);
        }
        SetSysProductModel model = SetSysProductModel_Invalid;
        if (R_SUCCEEDED(setsysGetProductModel(&model)))
            s.add("model", model == SetSysProductModel_Aula ? "OLED, HEG-001 (Aula)" : model == SetSysProductModel_Hoag ? "Lite, HDH-001 (Hoag)"
                           : model == SetSysProductModel_Iowa ? "HAC-001(-01) (Mariko)" : model == SetSysProductModel_Nx ? "HAC-001 (Erista)" : "");
        static SetSysDeviceNickName nick;
        memset(&nick, 0, sizeof nick);
        if (R_SUCCEEDED(setsysGetDeviceNickname(&nick))) s.add("nickname", text(nick.nickname, sizeof nick.nickname));
        if (docked) {  // the TV behind the dock: the monitor name inside its EDID
            static SetSysEdid edid;
            memset(&edid, 0, sizeof edid);
            if (R_SUCCEEDED(setsysGetEdid(&edid))) {
                const uint8_t* e = (const uint8_t*)&edid;
                for (int o = 54; o <= 108; o += 18)
                    if (!e[o] && !e[o + 1] && e[o + 3] == 0xfc) {
                        std::string n((const char*)e + o + 5, 13);
                        n = n.substr(0, n.find('\n'));
                        s.add("tv", text(n.c_str(), n.size()));
                    }
            }
        }
        setsysExit();
    }
    if (R_SUCCEEDED(setInitialize())) {
        SetRegion r;
        static const char* kRegions[] = {"JPN", "USA", "EUR", "AUS", "HTK", "CHN"};
        if (R_SUCCEEDED(setGetRegionCode(&r)) && (unsigned)r < 6) s.add("region", kRegions[r]);
        setExit();
    }
    if (hasMac) s.add("wifi_mac", hex(mac, 6, ":"));
    s.add("bt_mac", bt);
    s.add("device_id", devId);
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
        static NifmNetworkProfileData prof;  // holds the Wi-Fi password too: only the name is copied
        memset(&prof, 0, sizeof prof);
        if (R_SUCCEEDED(nifmGetCurrentNetworkProfile(&prof))) {
            size_t n = prof.wireless_setting_data.ssid_len;
            if (n <= sizeof prof.wireless_setting_data.ssid) s.add("wifi_name", text(prof.wireless_setting_data.ssid, n));
        }
        memset(&prof, 0, sizeof prof);
        nifmExit();
    }
    if (R_SUCCEEDED(splInitialize())) {
        u64 v = 0;
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65007, &v))) s.add("system", v ? "emummc" : "sysmmc");  // ExosphereEmummcType
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65005, &v))) s.add("cal0blank", v ? "1" : "0");        // ExosphereBlankProdInfo
        splExit();
    }
    s.add("uptime_s", num(platUptimeMs() / 1000));
    return s;
}

DevSection battery() {
    DevSection s;
    s.id = "battery";
    if (R_SUCCEEDED(psmInitialize())) {
        double v = 0;
        if (R_SUCCEEDED(psmGetBatteryAgePercentage(&v)) && v > 0 && v <= 110) s.add("health_pct", num((long long)(v + 0.5)));
        psmExit();
    }
    if (R_SUCCEEDED(setcalInitialize())) {
        SetBatteryLot lot = {};
        if (R_SUCCEEDED(setcalGetBatteryLot(&lot))) s.add("lot", text(lot.lot, sizeof lot.lot));
        u32 lcd = 0;
        if (R_SUCCEEDED(setcalGetLcdVendorId(&lcd)) && lcd) {
            char t[12];
            snprintf(t, sizeof t, "0x%X", lcd);
            if (const char* n = panelName(lcd)) s.add("screen", n);
            s.add("screen_id", t);
        }
        setcalExit();
    }
    return s;
}

void addCid(DevSection& s, const uint8_t* cid, bool mmc) {
    CardId c;
    if (parseCid(cid, mmc, c)) {
        const char* m = cardMaker(c.maker, mmc);
        char id[8];
        snprintf(id, sizeof id, "0x%02X", c.maker);
        s.add("maker", m ? m : id);
        s.add("name", c.name);
        s.add("serial", c.serial);
        s.add("made", c.date);
    }
    s.add("cid", hex(cid, 16));
}

}  // namespace

std::vector<DevSection> platDevice(bool docked) {
    std::vector<DevSection> out;
    DevSection factory;
    out.push_back(console(docked, factory));
    out.push_back(battery());
    out.push_back(factory);
    out.push_back(software());

    DevSection sd, emmc;
    sd.id = "sd";
    emmc.id = "emmc";
    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    s64 v = 0;
    if (fs && R_SUCCEEDED(fsFsGetTotalSpace(fs, "/", &v))) sd.add("total_b", num(v));
    if (fs && R_SUCCEEDED(fsFsGetFreeSpace(fs, "/", &v))) sd.add("free_b", num(v));
    FsDeviceOperator op;
    if (R_SUCCEEDED(fsOpenDeviceOperator(&op))) {
        uint8_t cid[16] = {};
        if (R_SUCCEEDED(fsDeviceOperatorGetSdCardCid(&op, cid, sizeof cid, sizeof cid))) addCid(sd, cid, false);
        memset(cid, 0, sizeof cid);
        if (R_SUCCEEDED(fsDeviceOperatorGetMmcCid(&op, cid, sizeof cid, sizeof cid))) addCid(emmc, cid, true);
        static uint8_t ext[512];
        memset(ext, 0, sizeof ext);
        if (R_SUCCEEDED(fsDeviceOperatorGetMmcExtendedCsd(&op, ext, sizeof ext, sizeof ext))) {
            // Wear estimate kept by the chip: 1 = 0-10% used ... 11 = over its rated life.
            if (ext[268] >= 1 && ext[268] <= 11) emmc.add("wear_a", num(ext[268]));
            if (ext[269] >= 1 && ext[269] <= 11) emmc.add("wear_b", num(ext[269]));
        }
        fsDeviceOperatorClose(&op);
    }
    out.push_back(sd);
    out.push_back(emmc);

    if (R_SUCCEEDED(hidsysInitialize())) {
        HidsysUniquePadId ids[10];
        s32 n = 0;
        if (R_SUCCEEDED(hidsysGetUniquePadIds(ids, 10, &n)))
            for (int i = 0; i < n && i < 10; i++) {
                DevSection p;
                p.id = "pad";
                p.player = 0;
                HidsysUniquePadType type = HidsysUniquePadType_Embedded;
                hidsysGetUniquePadType(ids[i], &type);
                p.type = type == HidsysUniquePadType_FullKeyController ? "pro" : type == HidsysUniquePadType_LeftController ? "joy_left"
                         : type == HidsysUniquePadType_RightController ? "joy_right" : type == HidsysUniquePadType_Embedded ? "handheld" : "other";
                HidsysUniquePadSerialNumber sn = {};
                if (R_SUCCEEDED(hidsysGetUniquePadSerialNumber(ids[i], &sn))) p.add("serial", text(sn.serial_number, sizeof sn.serial_number));
                BtdrvAddress a = {};
                if (R_SUCCEEDED(hidsysGetUniquePadBluetoothAddress(ids[i], &a))) {
                    static const uint8_t none[6] = {};
                    if (memcmp(a.address, none, 6)) p.add("bt_mac", hex(a.address, 6, ":"));
                }
                out.push_back(p);
            }
        hidsysExit();
    }
    return out;
}
