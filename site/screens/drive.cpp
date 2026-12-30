// Feeds the real app.cpp with the values seen on the real Cardputer and prints its draw calls.
#include "app.h"
#include "link.h"
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
static Shared S; static uint32_t T = 1000;
const char* const kModes[4] = {"handheld", "charging_usb", "charging_official", "docked"};
void linkStart() {} void linkNetwork(bool, const std::string&) {} void linkTarget(const std::string&, const std::string&) {} void linkToken(const std::string&) {}
Shared linkGet() { return S; } std::string linkTakeNotice() { return ""; } void linkPair(const std::string&) {} void linkUnpair() {} void linkOverride(int, int) {} void linkOverrideClear(const char*) {} void linkGovernorKeep(int, bool) {}
void linkGovernor(int, bool) {} void linkGovernorReset() {} void linkSaveProfile(int, int, const std::string&, const std::string&) {} void linkSnapshot() {} void linkWatchCheats(bool) {} void linkSetCheat(int, bool) {}
void linkWatchUv(bool) {} void linkUvTry(const std::vector<UvChange>&) {} void linkUvKeep() {} void linkUvCancel() {}
void linkUnlock(bool) {} void linkAutostart(bool) {} void linkUsb30(bool) {} void linkPower(bool) {}
struct Host : Platform {
    uint32_t ms() override { return T; } void save(const Settings&) override {} void applyWifi(const Settings&) override {} bool wifiUp() override { return true; }
    int rssi() override { return -45; } std::string localIp() override { return ""; } int apClients() override { return 0; } std::string apName() override { return ""; }
    void scanStart() override {} bool scanResult(std::vector<WifiNet>&) override { return true; } int battery() override { return 100; } void brightness(int) override {}
} host;
int main(int argc, char** argv) {  // drive <state file>
    std::ifstream in(argv[1]); std::string line; Settings cfg; cfg.setupDone = true; cfg.expert = true;
    S.conn = Conn::Online; S.paired = true; S.live.mode = "docked"; S.live.tid = "0100F2C0115B6000"; S.live.hasPower = true;
    std::vector<std::string> keys; std::vector<std::vector<float>> hist;
    while (std::getline(in, line)) {
        std::istringstream is(line); std::string k; is >> k; Live& v = S.live;
        if (k == "ru") cfg.ru = true;
        else if (k == "simple") cfg.expert = false;
        else if (k == "uv") {  // the console's own values, as swmon reports them; "trial": one is running
            std::string what; is >> what;
            S.uv.known = true;
            auto p = [&](const char* key, int v, int lo, int hi, int step, int max, int risk) {
                UvParam u; u.key = key; u.value = v; u.lo = lo; u.hi = hi; u.step = step; u.maxStep = max; u.risk = risk; S.uv.params.push_back(u); };
            p("cpu_uv_low", 1, 0, 8, 1, 1, 1); p("cpu_uv_high", 1, 0, 13, 1, 1, 1); p("cpu_vmin_low", 620, 550, 750, 5, 20, -1);
            p("cpu_vmin_high", 850, 650, 900, 5, 25, -1); p("gpu_table", 2, 0, 4, 1, 1, 1); p("gpu_offset", 10, -50, 20, 5, 10, -1); p("gpu_vmin", 590, 480, 795, 5, 20, -1);
            auto m = [&](const char* key, int v, int lo, int hi, int risk) {
                UvParam u; u.key = key; u.value = v; u.lo = lo; u.hi = hi; u.step = 1; u.maxStep = 1; u.risk = risk; S.uv.ram.push_back(u); };
            m("ram_mhz", 2500000, 1600000, 3200000, 1); m("t1", 4, 0, 7, 1); m("t2", 4, 0, 7, 1); m("t3", 5, 0, 9, 1); m("t4", 4, 0, 6, 1); m("t5", 5, 0, 10, 1);
            m("t6", 5, 0, 9, 1); m("t7", 6, 0, 9, 1);
            if (what == "trial") { S.uv.trial = "running"; S.uv.changes = {{"cpu_uv_low", 0, 1}, {"cpu_uv_high", 0, 1}}; S.live.uvTrial = "running"; }
        }
        else if (k == "key") { std::string a; is >> a; keys.push_back(a); }
        else if (k == "cpu") is >> v.cpu.mhz >> v.cpu.targetMhz >> v.cpu.overrideMhz >> v.cpu.mv >> v.cpu.load >> v.gov[0];
        else if (k == "gpu") is >> v.gpu.mhz >> v.gpu.targetMhz >> v.gpu.overrideMhz >> v.gpu.mv >> v.gpu.load >> v.gov[1];
        else if (k == "misc") is >> v.ram.mhz >> v.ram.load >> v.tSoc >> v.fan >> v.fps >> v.batPct >> v.powerW, v.tCpu = v.tSoc + 2, v.tGpu = v.tSoc + 1;
        else if (k == "profile") { S.profileOk = true; for (auto& m : S.profile) for (int& x : m) is >> x; }
        else if (k == "cheat") { Cheat c{(int)S.cheats.size(), "", false, false}; int on; is >> on; c.on = on; std::getline(is >> std::ws, c.name); S.cheats.push_back(c); S.cheatsOk = true; }
        else if (k == "hist") { std::vector<float> r(6); for (float& x : r) is >> x; hist.push_back(r); }
    }
    // the System and Sensors pages, as read from the console
    Live& d = S.live; d.extras = true; d.renderHeight = 896; d.refreshHz = 60; d.usb30 = d.usb30Saved = 0; d.autostart = 1; d.charger = "enough"; d.net = "ethernet";
    d.tPcb = 52; d.tSkin = 46; d.tBat = 41; d.batMv = 4175; d.powerAvgW = 0; d.ram.targetMhz = 2500; d.ramUsed = 3584;
    appBegin(&host, cfg);
    Live keep = S.live;
    for (auto& r : hist) { S.live.cpu.load = r[0]; S.live.gpu.load = r[1]; S.live.ram.load = r[2]; S.live.tSoc = r[3]; S.live.fan = (int)(r[4] + .5f); S.live.powerW = r[5]; S.seq++; appTick(); }
    S.live = keep; S.seq++; appTick();
    for (auto& a : keys) { Key k; if (a == "down") k.down = true; else k.ch = a[0]; appKey(k); }
    T += 100000; M5Canvas c; appDraw(c); std::cout << c.out;
}
