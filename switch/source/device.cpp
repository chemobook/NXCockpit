// Serial numbers, addresses and card identity for GET /api/v1/device. Every service is opened for
// the one read and closed again, so nothing extra is held when the console sleeps or restarts.
#include "core.hpp"
#include "ids.hpp"

#include <switch.h>
#include <cstring>
#include <dirent.h>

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

// With cal0blank the system reports XAW00000000000. Atmosphere keeps its own copy of the calibration
// data on the SD card, named by the real serial. A copy is used only if it is this console's: its
// Wi-Fi address has to match (a card can travel between consoles).
std::string serialFromBackup(const uint8_t* mac) {
    static const char* kDir = "/atmosphere/automatic_backups";
    DIR* d = opendir(kDir);
    if (!d) return "";
    std::string found;
    while (dirent* e = readdir(d)) {
        std::string sn = serialFromBackupName(e->d_name);
        if (sn.empty()) continue;
        FILE* f = fopen((std::string(kDir) + "/" + e->d_name).c_str(), "rb");
        if (!f) continue;
        char magic[4] = {};
        uint8_t m[6] = {};
        bool ok = fread(magic, 1, 4, f) == 4 && memcmp(magic, "CAL0", 4) == 0 && fseek(f, 0x210, SEEK_SET) == 0 &&
                  fread(m, 1, 6, f) == 6 && mac && memcmp(m, mac, 6) == 0;
        fclose(f);
        if (ok) { found = sn; break; }
    }
    closedir(d);
    return found;
}

DevSection console(bool docked) {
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
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysSerialNumber sn = {};
        std::string serial;
        if (R_SUCCEEDED(setsysGetSerialNumber(&sn))) serial = text(sn.number, sizeof sn.number);
        if (serial.empty() || serial.compare(0, 9, "XAW000000") == 0) {
            std::string real = serialFromBackup(hasMac ? mac : nullptr);
            s.add("serial", real);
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
        if (R_SUCCEEDED(setcalGetLcdVendorId(&lcd)) && lcd) { char t[12]; snprintf(t, sizeof t, "0x%X", lcd); s.add("screen_id", t); }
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
    out.push_back(console(docked));
    out.push_back(battery());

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
