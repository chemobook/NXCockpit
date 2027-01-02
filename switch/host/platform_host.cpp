// Computer implementation of the platform interface with fake data.
// Lets the real swmon network code run on Linux/macOS for testing: make -C host && ./host/swmon-host
#include "../source/core.hpp"
#include "../source/server.hpp"
#include "../source/store.hpp"

#include <arpa/inet.h>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <sys/stat.h>

static Profile g_global, g_totk;
static uint32_t g_override[MOD_COUNT] = {0, 0, 0};
static uint64_t g_t0 = 0;
static uint64_t g_pairAt = 0;
static bool g_watch = false;

uint64_t platMonoMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
uint64_t platNowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
bool platInit() {
    g_t0 = platMonoMs();
    for (int k = 0; k < MOD_COUNT; k++) { g_totk.mhz[MODE_HANDHELD][k] = g_totk.mhz[MODE_DOCKED][k] = (uint32_t[]){1963, 1152, 2400}[k]; }
    return true;
}
void platExit() {}
uint32_t platIpv4() { return inet_addr("127.0.0.1"); }

void platInfo(Info& o) {
    o.name = "Switch OLED (host test)"; o.model = "oled"; o.soc = "mariko";
    o.fw = "23.5.0"; o.ams = "1.12.2";
    o.hocRunning = true; o.hocVersion = "2.6.1"; o.hocApi = 2; o.kipLoaded = true; o.kipVersion = 261;
}
bool platHw(Hw& o) {
    int s[3] = {1600, 1600, 1600}, q[3] = {400, 500, 300};
    for (int i = 0; i < 3; i++) { o.speedo[i] = s[i]; o.iddq[i] = q[i]; }
    o.dramId = 24; o.dram8gb = false; o.valid = true;
    return true;
}
static float wave(float base, float amp, float period) {
    float t = (platMonoMs() - g_t0) / 1000.0f;
    return base + amp * sinf(2 * 3.14159f * t / period) + (rand() % 100 - 50) / 50.0f;
}
static int g_gov[2] = {-1, -1};
#include <unistd.h>
void platNetReset() {}
#include <csignal>
// Test hooks: SIGUSR1 = going to sleep, SIGUSR2 = woke up.
static volatile sig_atomic_t g_power = 0;
static void onPower(int sig) { g_power = sig == SIGUSR1 ? 1 : 2; }
Power platPowerPoll() {
    static bool hooked = false;
    if (!hooked) { signal(SIGUSR1, onPower); signal(SIGUSR2, onPower); hooked = true; }
    return g_power == 1 ? Power::Down : g_power == 2 ? Power::Up : Power::None;
}
void platPowerRelease() {}
void platPowerAck() { g_power = 0; }
#include <cstdlib>
void platShutdown() { exit(0); }
void platSleepMs(int ms) { usleep(ms * 1000); }
static bool g_usb30 = false, g_autostart = getenv("SWMON_AUTOSTART") != nullptr;
bool platAutostart(bool on) { g_autostart = on; return true; }
bool platUsb30(bool on) { g_usb30 = on; return true; }
bool platAppRunning() { return false; }
bool platPadOpen() { platLog("host: virtual controller on"); return true; }
bool platPadHome(bool down) { if (down) platLog("host: HOME"); return true; }
void platPadClose() { platLog("host: virtual controller off"); }
bool platUserInput() { return getenv("SWMON_INPUT") != nullptr; }
void platUserInputEnd() {}
bool platPower(bool reboot) { platLog("host: would %s the console", reboot ? "restart" : "turn off"); return true; }
bool platState(State& s) {
    s = State();
    s.tMs = platNowMs();
    s.mode = "handheld";
    s.pads = {{1, "pro", 1, 3, false}, {0, "handheld", 2, 4, true}};
    s.charger = 1; s.netType = 1; s.wifiBars = 2; s.renderHeight = 720; s.refreshHz = 60; s.usb30 = 0; s.usb30Saved = g_usb30; s.autostart = g_autostart;
    for (int i = 0; i < 2; i++) s.gov[i] = g_gov[i] < 0 ? 1 : g_gov[i];
    s.appTid = 0x0100F2C0115B6000ULL;
    uint32_t base[MOD_COUNT];
    for (int k = 0; k < MOD_COUNT; k++) {
        base[k] = g_override[k] ? g_override[k] : g_totk.mhz[MODE_HANDHELD][k];
        s.mod[k].mhz = s.mod[k].targetMhz = base[k];
        s.mod[k].overrideMhz = g_override[k];
    }
    s.mod[MOD_CPU].loadPct = wave(55, 15, 23); s.mod[MOD_GPU].loadPct = wave(70, 12, 31); s.mod[MOD_RAM].loadPct = wave(40, 8, 17);
    s.mod[MOD_CPU].mv = 620 + (int)((base[MOD_CPU] - 612) * 0.24f); s.mod[MOD_GPU].mv = 590 + (int)(base[MOD_GPU] * 0.12f);
    s.ramUsedMb = (int)wave(3170, 50, 60); s.ramTotalMb = 3982; s.vdd2Mv = 1175; s.vddqMv = 640; s.socMv = 750;
    s.tSoc = wave(60, 3, 90); s.tPcb = s.tSoc - 10; s.tSkin = s.tSoc - 20; s.tBat = 34; s.tCpu = s.tSoc - 0.4f; s.tGpu = s.tSoc + 0.3f; s.tDram = 48;
    s.fanPct = (int)((s.tSoc - 40) * 2.2f);
    s.powerNowMw = -(int)(wave(7.0f, 0.5f, 40) * 1000); s.powerAvgMw = s.powerNowMw + 200; s.hasPower = true;
    s.batteryPct = 82.4f; s.batteryMv = 4012; s.fps = 30;
    return true;
}
std::vector<DevSection> platDevice(bool) {  // made-up values
    DevSection c, b, sd, e, p;
    c.id = "console"; b.id = "battery"; sd.id = "sd"; e.id = "emmc"; p.id = "pad";
    c.add("serial", "XTW00000000001"); c.add("serial_system", "XAW00000000000"); c.add("model", "OLED, HEG-001 (Aula)");
    c.add("nickname", "Switch"); c.add("region", "EUR"); c.add("wifi_mac", "00:00:5E:00:53:01"); c.add("bt_mac", "00:00:5E:00:53:02");
    c.add("device_id", "0000000000000000"); c.add("wifi_name", "Home"); c.add("system", "emummc"); c.add("cal0blank", "1"); c.add("uptime_s", "5400");
    b.add("health_pct", "98"); b.add("lot", "000000000000"); b.add("screen", "Samsung AMS699VC01"); b.add("screen_id", "0x1");
    sd.add("total_b", "255000000000"); sd.add("free_b", "64000000000"); sd.add("maker", "Samsung"); sd.add("name", "EXAMPL"); sd.add("serial", "00000001"); sd.add("made", "10.2022");
    e.add("maker", "SK Hynix"); e.add("name", "hC8aP>"); e.add("serial", "00000002"); e.add("made", "01.2022"); e.add("wear_a", "1"); e.add("wear_b", "1");
    p.player = 0; p.type = "pro"; p.add("serial", "XCW00000000001"); p.add("bt_mac", "00:00:5E:00:53:03");
    DevSection f, w;
    f.id = "factory"; w.id = "software";
    f.add("config_id", "MP_00_00_00_00"); f.add("cal_version", "8"); f.add("color_code", "0x1");
    w.add("hekate", "6.5.5"); w.add("emummc_path", "emuMMC/RAW1"); w.add("modules", "ovlloader (420000000007E51A), swmon (0100000000005357)");
    w.add("fatal_count", "1"); w.add("fatal_last", "report_00000000");
    return {c, b, f, w, sd, e, p};
}
bool platFreqs(Module m, std::vector<uint32_t>& out) {
    static const std::vector<uint32_t> f[MOD_COUNT] = {
        {612, 714, 816, 918, 1020, 1122, 1224, 1326, 1428, 1581, 1683, 1785, 1887, 1963, 2091, 2193, 2295, 2397, 2499, 2601},
        {76, 153, 230, 307, 384, 460, 537, 614, 691, 768, 844, 921, 998, 1075, 1152, 1228, 1267},
        {1331, 1600, 1866, 2133, 2400, 2666, 2933, 3200}};
    out = f[m];
    return true;
}
bool platGetProfile(uint64_t tid, Profile& p) { p = tid == 0x0100F2C0115B6000ULL ? g_totk : tid ? Profile() : g_global; return true; }
bool platSetProfile(uint64_t tid, const Profile& p) {
    if (tid == 0x0100F2C0115B6000ULL) g_totk = p; else if (!tid) g_global = p;
    return true;
}
bool platOverride(Module m, uint32_t mhz) { g_override[m] = mhz; return true; }
bool platGovernor(int cpu, int gpu) {
    if (cpu != -2) g_gov[0] = cpu;
    if (gpu != -2) g_gov[1] = gpu;
    return true;
}
void platPairWatch(bool on) { if (on && !g_watch) g_pairAt = platMonoMs(); g_watch = on; }
bool platPairComboPressed() {  // simulated: the "button press" comes 5 s after a request
    if (g_watch && platMonoMs() - g_pairAt > 5000) { g_pairAt = platMonoMs(); return true; }
    return false;
}
// fake cheats for TotK 1.2.1: slot 0 is a master cheat, like Atmosphere
static std::vector<Cheat> g_cheats = {
    {0, "Master code", true, true},
    {1, "Disable RRS Lock for Handheld (Re-enable DRS) V2", true, false},
    {2, "Handheld 720p", false, false},
    {3, "Docked 1080p", false, false},
    {4, "Inf. Rupees", false, false},
};
CheatResult platCheats(uint64_t appTid, CheatList& out, std::string&) {
    out = CheatList();
    if (!appTid) return CHEAT_OK;
    out.tid = appTid;
    if (appTid != 0x0100F2C0115B6000ULL) return CHEAT_OK;
    out.bid = 0x9B4E43650501A4D4ULL;
    out.hasBid = true;
    out.cheats = g_cheats;
    return CHEAT_OK;
}
CheatResult platCheatSet(uint64_t appTid, uint32_t id, bool enabled, std::string& err) {
    if (appTid != 0x0100F2C0115B6000ULL) { err = "no cheat with this id"; return CHEAT_NOT_FOUND; }
    for (auto& c : g_cheats) if (c.id == id) {
        if (c.master) return CHEAT_MASTER;
        c.enabled = enabled;
        return CHEAT_OK;
    }
    err = "no cheat with this id";
    return CHEAT_NOT_FOUND;
}
bool platRandom(void* buf, size_t len) {
    static std::random_device rd;
    for (size_t i = 0; i < len; i++) ((uint8_t*)buf)[i] = (uint8_t)rd();
    return true;
}
const char* platSdRoot() { return "./sdroot"; }

// Restarting this program stands for restarting the console (the pairing token survives in sdroot).
uint64_t platUptimeMs() { static const uint64_t base = platMonoMs(); return platMonoMs() - base; }
uint32_t platMaxRamKhz() { return getenv("SWMON_NO_KIP") ? 1600000 : 2500000; }
bool platSdReady() { return true; }
void platSdCommit() {}
void platLog(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr);
}

static volatile bool g_run = true;
int main() {
    platUptimeMs();
    signal(SIGINT, [](int) { g_run = false; });
    signal(SIGPIPE, SIG_IGN);
    mkdir("./sdroot", 0777);
    mkdirs("/config/swmon");
    platInit();
    platLog("swmon host test on http://127.0.0.1:%d", SWMON_HTTP_PORT);
    serverRun(&g_run);
    return 0;
}
