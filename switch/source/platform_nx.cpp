// Switch implementation of the platform interface: libnx + Horizon OC (hoc:clk).
#include "core.hpp"
#include "store.hpp"

#include <sys/stat.h>
#include <switch.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>

extern "C" {
#include <hocclk/client/ipc.h>
}

namespace {
bool g_hoc = false;          // hoc:clk connected
u32 g_hocApi = 0;
bool g_full = false;         // API matches ours: full context + writes allowed
bool g_nifm = false, g_time = false, g_hid = false;
bool g_padWatch = false;
u64 g_prevButtons = 0;
HocClkContext g_ctx;
u32 g_freqHz[MOD_COUNT][HOCCLK_FREQ_LIST_MAX];
u32 g_freqCount[MOD_COUNT] = {0, 0, 0};

// CPU load: idle ticks can only be read for the core a thread runs on, so one tiny thread per core
// wakes once a second, reads its own idle counter and goes back to sleep.
Thread g_loadThreads[4];
volatile u64 g_idle[4] = {0, 0, 0, 0}, g_idleAt[4] = {0, 0, 0, 0};
volatile float g_coreLoad[4] = {-1, -1, -1, -1};
volatile bool g_loadRun = false;
void loadThread(void* arg) {
    int core = (int)(uintptr_t)arg;
    u64 prevIdle = 0, prevTick = 0;
    while (g_loadRun) {
        u64 idle = 0, tick = armGetSystemTick();
        if (R_SUCCEEDED(svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, -1))) {
            if (prevTick && tick > prevTick) {
                float busy = 1.0f - (float)(idle - prevIdle) / (float)(tick - prevTick);
                g_coreLoad[core] = busy < 0 ? 0 : busy > 1 ? 100 : busy * 100;
            }
            prevIdle = idle; prevTick = tick;
        }
        svcSleepThread(1000000000ULL);
    }
}
void startLoadThreads() {
    g_loadRun = true;
    for (int c = 0; c < 4; c++)
        if (R_SUCCEEDED(threadCreate(&g_loadThreads[c], loadThread, (void*)(uintptr_t)c, nullptr, 0x1000, 0x3F, c)))
            threadStart(&g_loadThreads[c]);
}
void stopLoadThreads() {
    g_loadRun = false;
    for (int c = 0; c < 4; c++) { threadWaitForExit(&g_loadThreads[c]); threadClose(&g_loadThreads[c]); }
}
float cpuLoadPct() {  // busiest core, like Horizon OC's CPUMax
    float m = -1;
    for (int c = 0; c < 4; c++) if (g_coreLoad[c] > m) m = g_coreLoad[c];
    return m;
}
u64 g_ctxAt = 0;

bool hocConnect() {
    if (g_hoc) return true;
    if (R_FAILED(hocclkIpcInitialize())) return false;
    g_hoc = true;
    if (R_FAILED(hocclkIpcGetAPIVersion(&g_hocApi))) g_hocApi = 0;
    g_full = g_hocApi == HOCCLK_IPC_API_VERSION;
    platLog("hoc:clk connected, api %u%s", g_hocApi, g_full ? "" : " (read-only: different API)");
    return true;
}

bool readCtx() {
    if (!hocConnect()) return false;
    u64 now = armTicksToNs(armGetSystemTick()) / 1000000ULL;
    if (g_ctxAt && now - g_ctxAt < 150) return true;
    if (R_FAILED(hocclkIpcGetCurrentContext(&g_ctx))) {
        // hoc-clk restarted or exited: reconnect next time
        hocclkIpcExit(); g_hoc = false; g_full = false;
        return false;
    }
    g_ctxAt = now;
    return true;
}

HocClkModule hocModule(Module m) {
    return m == MOD_CPU ? HocClkModule_CPU : m == MOD_GPU ? HocClkModule_GPU : HocClkModule_MEM;
}
// our Mode -> HocClkProfile (skips the "charging" marker)
HocClkProfile hocProfile(int mode) {
    static const HocClkProfile map[MODE_COUNT] = {HocClkProfile_Handheld, HocClkProfile_HandheldChargingUSB,
                                                  HocClkProfile_HandheldChargingOfficial, HocClkProfile_Docked};
    return map[mode];
}
const char* profileName(u32 p) {
    switch (p) {
        case HocClkProfile_Handheld: return "handheld";
        case HocClkProfile_HandheldCharging: return "charging";
        case HocClkProfile_HandheldChargingUSB: return "charging_usb";
        case HocClkProfile_HandheldChargingOfficial: return "charging_official";
        case HocClkProfile_Docked: return "docked";
        default: return "unknown";
    }
}
u32 mhz(u32 hz) { return hz / 1000000; }  // truncate, as Horizon OC profiles do (1963.5 MHz -> 1963)
}  // namespace

static void powerInit();
static void powerExit();

bool platInit() {
    powerInit();
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) g_nifm = true;
    if (R_SUCCEEDED(timeInitialize())) g_time = true;
    hocConnect();  // may fail if hoc-clk starts later; retried on every read
    startLoadThreads();
    return true;
}

void platExit() {
    powerExit();
    stopLoadThreads();
    if (g_hoc) hocclkIpcExit();
    if (g_hid) hidExit();
    if (g_time) timeExit();
    if (g_nifm) nifmExit();
}

uint64_t platMonoMs() { return armTicksToNs(armGetSystemTick()) / 1000000ULL; }

uint64_t platNowMs() {
    u64 sec = 0;
    if (g_time && R_SUCCEEDED(timeGetCurrentTime(TimeType_UserSystemClock, &sec))) return sec * 1000ULL + platMonoMs() % 1000;
    return 0;
}

void platSleepMs(int ms) { svcSleepThread((s64)ms * 1000000LL); }

uint32_t platIpv4() {
    u32 ip = 0;
    if (g_nifm && R_SUCCEEDED(nifmGetCurrentIpAddress(&ip))) return ip;  // network byte order
    return 0;
}

void platInfo(Info& o) {
    SetSysFirmwareVersion fw;
    if (R_SUCCEEDED(setsysInitialize())) {
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) o.fw = fw.display_version;
        setsysExit();
    }
    if (R_SUCCEEDED(splInitialize())) {
        u64 v = 0;
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65000, &v))) {  // Atmosphere: ExosphereApiVersion
            char b[16];
            snprintf(b, sizeof b, "%u.%u.%u", (u32)(v >> 56) & 0xff, (u32)(v >> 48) & 0xff, (u32)(v >> 40) & 0xff);
            o.ams = b;
        }
        splExit();
    }
    o.hocRunning = hocConnect();
    o.hocApi = g_hocApi;
    if (o.hocRunning) {
        char ver[64] = {0};
        if (R_SUCCEEDED(hocclkIpcGetVersionString(ver, sizeof ver - 1))) o.hocVersion = ver;
    }
    if (readCtx() && g_full) {
        static const char* models[] = {"v1", "v2", "lite", "oled"};
        static const char* names[] = {"Switch", "Switch", "Switch Lite", "Switch OLED"};
        u32 t = g_ctx.consoleType;
        if (t < 4) { o.model = models[t]; o.name = names[t]; }
        o.soc = (t == HocClkConsoleType_Icosa) ? "erista" : "mariko";
        o.kipLoaded = g_ctx.isKipLoaded || g_ctx.kipVersion > 0;  // isKipLoaded stays false on 2.6.1 even with the KIP active
        o.kipVersion = g_ctx.kipVersion;
    }
}

bool platHw(Hw& o) {
    if (!readCtx() || !g_full) return false;
    for (int i = 0; i < 3; i++) { o.speedo[i] = g_ctx.speedos[i]; o.iddq[i] = g_ctx.iddq[i]; }
    o.dramId = g_ctx.dramID;
    // Horizon OC 2.6.1 reports 0 here, so the id is read from the system itself
    if (R_SUCCEEDED(splInitialize())) {
        u64 v = 0;
        if (R_SUCCEEDED(splGetConfig(SplConfigItem_DramId, &v))) o.dramId = (int)v;
        splExit();
    }
    o.dram8gb = g_ctx.isDram8GB;
    o.waferX = g_ctx.waferX; o.waferY = g_ctx.waferY;
    o.valid = true;
    return true;
}

// Horizon OC keeps the governor as one packed word: a temporary override if set, else the game
// profile, else the global one. A non-zero override replaces the whole word, so both parts are written.
static u32 govProfileWord(u64 tid, u32 profile) {
    static u64 forTid = ~0ULL, at = 0;
    static u32 forProfile = ~0u, word = 0;
    u64 now = armTicksToNs(armGetSystemTick()) / 1000000ULL;
    if (tid == forTid && profile == forProfile && now - at < 3000) return word;
    forTid = tid; forProfile = profile; at = now; word = 0;
    u32 p = profile == HocClkProfile_HandheldCharging ? (u32)HocClkProfile_Handheld : profile;
    u64 ids[2] = {tid, HOCCLK_GLOBAL_PROFILE_TID};
    for (u64 id : ids) {
        HocClkTitleProfileList l;
        if (!id || R_FAILED(hocclkIpcGetProfiles(id, &l))) continue;
        word = l.mhzMap[p][HocClkModule_Governor];
        if (!word && p != HocClkProfile_Docked) word = l.mhzMap[HocClkProfile_Handheld][HocClkModule_Governor];
        if (word) break;
    }
    return word;
}

bool platGovernor(int cpu, int gpu) {  // -1 both: follow profiles; -2: keep that part
    if (!readCtx() || !g_full) return false;
    u32 word = 0;
    if (cpu != -1 || gpu != -1) {
        u32 cur = g_ctx.stable.overrideFreqs[HocClkModule_Governor];
        if (!cur) cur = govProfileWord(g_ctx.applicationId, g_ctx.profile);
        auto part = [](int want, u8 now) -> u8 {
            bool on = want >= 0 ? want == 1 : now == ComponentGovernor_Enabled;
            return on ? ComponentGovernor_Enabled : ComponentGovernor_Disabled;
        };
        word = GovernorStatePack(part(cpu, GovernorStateCpu(cur)), part(gpu, GovernorStateGpu(cur)), part(-2, GovernorStateVrr(cur)));
    }
    if (R_FAILED(hocclkIpcSetOverride(HocClkModule_Governor, word))) return false;
    g_ctxAt = 0;
    return true;
}

static bool g_extrasHid = false;
static u64 g_extrasAt = 0;  // 0 = read controllers, charger, network and USB 3.0 again now

// ---- forced USB 3.0 (Atmosphere system_settings.ini; read at boot)
static const char* kSettingsIni = "/atmosphere/config/system_settings.ini";

static std::string readFile(const char* path) {
    std::string d;
    FILE* f = fopen(path, "rb");
    if (!f) return d;
    char b[1024];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0 && d.size() < 65536) d.append(b, n);
    fclose(f);
    return d;
}

// Finds "usb30_force_enabled" inside [usb]. Returns the line start, npos if absent; sets where [usb] ends its header.
static size_t findUsbKey(const std::string& d, size_t& sectionBody) {
    bool inUsb = false;
    sectionBody = std::string::npos;
    for (size_t p = 0; p < d.size();) {
        size_t e = d.find('\n', p);
        size_t next = e == std::string::npos ? d.size() : e + 1;
        size_t q = d.find_first_not_of(" \t", p);
        if (q != std::string::npos && q < next) {
            if (d[q] == '[') {
                inUsb = d.compare(q, 5, "[usb]") == 0;
                if (inUsb) sectionBody = next;
            } else if (inUsb && d.compare(q, 19, "usb30_force_enabled") == 0) return p;
        }
        p = next;
    }
    return std::string::npos;
}

static int usb30Saved() {
    std::string d = readFile(kSettingsIni);
    size_t body, at = findUsbKey(d, body);
    if (at == std::string::npos) return d.empty() ? -1 : 0;
    size_t bang = d.find("u8!", at), eol = d.find('\n', at);
    if (bang == std::string::npos || (eol != std::string::npos && bang > eol)) return -1;
    return strtoul(d.c_str() + bang + 3, nullptr, 0) ? 1 : 0;
}

bool platUsb30(bool on) {
    recoverFile(kSettingsIni);
    std::string d = readFile(kSettingsIni);
    if (d.size() >= 65536) return false;
    mkdir("/atmosphere/config", 0777);
    if (!d.empty()) {
        mkdir("/config/swmon/backup", 0777);
        char bak[96];
        snprintf(bak, sizeof bak, "/config/swmon/backup/system_settings-%llu.ini", (unsigned long long)platNowMs());
        FILE* f = fopen(bak, "wb");
        if (!f) return false;
        bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
        if (fclose(f) || !ok) return false;
    }
    std::string line = std::string("usb30_force_enabled = u8!0x") + (on ? "1" : "0") + "\n";
    size_t body, at = findUsbKey(d, body);
    if (at != std::string::npos) {
        size_t e = d.find('\n', at);
        d.replace(at, e == std::string::npos ? std::string::npos : e + 1 - at, line);
    } else if (body != std::string::npos) {
        if (body && d[body - 1] != '\n') line = "\n" + line;
        d.insert(body, line);
    } else {
        if (!d.empty() && d.back() != '\n') d += '\n';
        d += "[usb]\n" + line;
    }
    bool ok = writeFile(kSettingsIni, d);
    g_extrasAt = 0;
    return ok;
}

// ---- autostart: only swmon's own flag
static const char* kFlagDir = "/atmosphere/contents/0100000000005357/flags";
static const char* kBootFlag = "/atmosphere/contents/0100000000005357/flags/boot2.flag";

static bool hasBootFlag() {
    struct stat st;
    return stat(kBootFlag, &st) == 0;
}

bool platAutostart(bool on) {
    if (on) {
        mkdir(kFlagDir, 0777);
        if (!hasBootFlag()) {
            FILE* f = fopen(kBootFlag, "wb");
            if (!f || fclose(f)) return false;
        }
    } else {
        remove(kBootFlag);
    }
    g_extrasAt = 0;
    return hasBootFlag() == on;
}

// ---- virtual controller for the lock screen
alignas(0x1000) static u8 g_hdlsMem[0x1000];
static HiddbgHdlsSessionId g_hdls;
static HiddbgHdlsHandle g_hdlsPad;
static HiddbgHdlsState g_hdlsState;
static bool g_hdlsOn = false;

bool platAppRunning() {
    if (R_FAILED(pmdmntInitialize())) return false;
    u64 pid = 0;
    bool running = R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid)) && pid;
    pmdmntExit();
    return running;
}

bool platPadOpen() {
    Result rc = hiddbgInitialize();
    if (R_FAILED(rc)) { platLog("unlock: hiddbg failed 0x%x", rc); return false; }
    rc = hiddbgAttachHdlsWorkBuffer(&g_hdls, g_hdlsMem, sizeof g_hdlsMem);
    if (R_SUCCEEDED(rc)) {
        HiddbgHdlsDeviceInfo info = {};
        info.deviceType = HidDeviceType_FullKey3;
        info.npadInterfaceType = HidNpadInterfaceType_Bluetooth;
        info.singleColorBody = RGBA8_MAXALPHA(50, 50, 50);
        info.singleColorButtons = RGBA8_MAXALPHA(255, 255, 255);
        info.colorLeftGrip = info.colorRightGrip = RGBA8_MAXALPHA(50, 50, 50);
        rc = hiddbgAttachHdlsVirtualDevice(&g_hdlsPad, &info);
        if (R_FAILED(rc)) hiddbgReleaseHdlsWorkBuffer(g_hdls);
    }
    if (R_FAILED(rc)) { platLog("unlock: virtual controller failed 0x%x", rc); hiddbgExit(); return false; }
    g_hdlsState = {};
    g_hdlsState.battery_level = 4;
    g_hdlsOn = true;
    hiddbgSetHdlsState(g_hdlsPad, &g_hdlsState);
    return true;
}

bool platPadHome(bool down) {
    if (!g_hdlsOn) return false;
    g_hdlsState.buttons = down ? HiddbgNpadButton_Home : 0;
    Result rc = hiddbgSetHdlsState(g_hdlsPad, &g_hdlsState);
    if (R_FAILED(rc)) platLog("unlock: press failed 0x%x", rc);
    return R_SUCCEEDED(rc);
}

void platPadClose() {
    if (!g_hdlsOn) return;
    platPadHome(false);
    hiddbgDetachHdlsVirtualDevice(g_hdlsPad);
    hiddbgReleaseHdlsWorkBuffer(g_hdls);
    hiddbgExit();
    g_hdlsOn = false;
}

// ---- restart and power off
// spsm runs the whole shutdown (every service is told first, the SD card is flushed). Our own part of it
// arrives through psc, so the session is closed at once and nothing is held while the console goes down.
bool platPower(bool reboot) {
    Result rc = spsmInitialize();
    if (R_SUCCEEDED(rc)) { rc = spsmShutdown(reboot); spsmExit(); }
    if (R_FAILED(rc)) platLog("power: spsm failed 0x%x", rc);
    return R_SUCCEEDED(rc);
}

// ---- controllers, charger, network: change slowly, so read at most every 3 s
static void readExtras(State& s) {
    static State c;
    u64 now = armTicksToNs(armGetSystemTick()) / 1000000ULL;
    if (!g_extrasAt || now - g_extrasAt >= 3000) {
        g_extrasAt = now;
        c = State();
        // Shared memory reads only; input is never configured. The other services have few sessions, and
        // keeping them open can make the system run out of them at reboot, so they are closed again.
        if (!g_extrasHid) g_extrasHid = R_SUCCEEDED(hidInitialize());
        bool hidsys = R_SUCCEEDED(hidsysInitialize());
        for (int i = 0; g_extrasHid && i <= 8; i++) {
            HidNpadIdType id = i == 0 ? HidNpadIdType_Handheld : (HidNpadIdType)(HidNpadIdType_No1 + i - 1);
            u32 style = hidGetNpadStyleSet(id);
            if (!style) continue;
            Pad p;
            p.player = i;
            p.type = style & HidNpadStyleTag_NpadFullKey ? "pro" : style & HidNpadStyleTag_NpadHandheld ? "handheld"
                   : style & HidNpadStyleTag_NpadJoyDual ? "joycons" : style & HidNpadStyleTag_NpadJoyLeft ? "joy_left"
                   : style & HidNpadStyleTag_NpadJoyRight ? "joy_right" : "other";
            HidPowerInfo a = {}, b = {};
            if (style & HidNpadStyleTag_NpadJoyDual) {
                hidGetNpadPowerInfoSplit(id, &a, &b);
                if (b.battery_level < a.battery_level) a = b;  // show the weaker Joy-Con
            } else {
                hidGetNpadPowerInfoSingle(id, &a);
            }
            if (a.battery_level <= 4) p.battery = (int)a.battery_level;
            p.charging = a.is_charging;
            // Ask for the player's link first; the per-pad call reported "rail" for a Pro-style pad on FW 23.5.0.
            u8 npad = 0;
            HidsysUniquePadId ids[4];
            s32 n = 0;
            HidNpadInterfaceType itf = (HidNpadInterfaceType)0;
            if (hidsys && hosversionAtLeast(10, 0, 0) && R_FAILED(hidsysGetNpadInterfaceType(id, &npad))) npad = 0;
            if (hidsys && (R_FAILED(hidsysGetUniquePadsFromNpad(id, ids, 4, &n)) || n <= 0 || R_FAILED(hidsysGetUniquePadInterface(ids[0], &itf))))
                itf = (HidNpadInterfaceType)0;
            int link = npad >= 1 && npad <= 3 ? (int)npad : (int)itf;
            if (link >= 1 && link <= 3) p.conn = link;
            static int seen[9];
            if (seen[i] != 1 + npad * 100 + (int)itf * 10 + n) {
                seen[i] = 1 + npad * 100 + (int)itf * 10 + n;
                platLog("pad %d: style 0x%x, link %d, pad link %d, pads %d", i, style, (int)npad, (int)itf, (int)n);
            }
            c.pads.push_back(p);
        }
        if (hidsys) hidsysExit();
        bool psm = R_SUCCEEDED(psmInitialize());
        PsmChargerType ct;
        if (psm && R_SUCCEEDED(psmGetChargerType(&ct))) c.charger = (int)ct;
        if (psm) psmExit();
        NifmInternetConnectionType type;
        u32 bars = 0;
        NifmInternetConnectionStatus status;
        if (g_nifm && R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &bars, &status))) { c.netType = (int)type; c.wifiBars = (int)bars; }
        bool set = R_SUCCEEDED(setsysInitialize());
        u8 v = 0;
        u64 got = 0;
        if (set && R_SUCCEEDED(setsysGetSettingsItemValue("usb", "usb30_force_enabled", &v, sizeof v, &got)) && got == 1) c.usb30 = v ? 1 : 0;
        if (set) setsysExit();
        c.usb30Saved = usb30Saved();
        c.autostart = hasBootFlag() ? 1 : 0;
    }
    s.pads = c.pads; s.charger = c.charger; s.netType = c.netType; s.wifiBars = c.wifiBars;
    s.usb30 = c.usb30; s.usb30Saved = c.usb30Saved; s.autostart = c.autostart;
}

// ---- sleep and shutdown (psc)
static PscPmModule g_psc;
static bool g_pscOk = false, g_pscReady = false;
static PscPmState g_pscState = PscPmState_Awake;

static void powerInit() {
    if (R_FAILED(pscmInitialize())) return;
    const u32 deps[] = {PscPmModuleId_Fs};
    Result rc = pscmGetPmModule(&g_psc, (PscPmModuleId)0x5357, deps, 1, true);
    g_pscOk = R_SUCCEEDED(rc);
    if (!g_pscOk) { platLog("power: psc module failed 0x%x", rc); pscmExit(); }
}

Power platPowerPoll() {
    if (!g_pscOk) return Power::None;
    if (!g_pscReady) {
        if (R_FAILED(eventWait(&g_psc.event, 0))) return Power::None;
        u32 flags = 0;
        if (R_FAILED(pscPmModuleGetRequest(&g_psc, &g_pscState, &flags))) return Power::None;
        g_pscReady = true;
    }
    if (g_pscState == PscPmState_ReadyShutdown) return Power::Off;
    return g_pscState == PscPmState_Awake || g_pscState == PscPmState_ReadyAwaken || g_pscState == PscPmState_ReadyAwakenCritical
               ? Power::Up : Power::Down;
}

void platPowerAck() {
    if (!g_pscOk || !g_pscReady) return;
    pscPmModuleAcknowledge(&g_psc, g_pscState);
    g_pscReady = false;
}

static void powerExit() {
    if (!g_pscOk) return;
    pscPmModuleFinalize(&g_psc);
    pscPmModuleClose(&g_psc);
    pscmExit();
    g_pscOk = false;
}

void platPowerRelease() {
    platPairWatch(false);
    if (g_extrasHid) { hidExit(); g_extrasHid = false; }
    g_extrasAt = 0;
    if (g_hoc) { hocclkIpcExit(); g_hoc = false; g_full = false; }  // reconnects on the next read
}

// Nothing of ours may be left open while the console powers off: a hang here needs a held power button.
void platShutdown() {
    platPowerRelease();
    stopLoadThreads();
    socketExit();
    if (g_time) timeExit();
    if (g_nifm) nifmExit();
    fsdevUnmountAll();
    fsExit();
    platPowerAck();
    powerExit();
    svcExitProcess();
}

bool platState(State& s) {
    s = State();
    s.tMs = platNowMs();

    // RAM used/total across all pools (one cheap kernel call per pool)
    u64 used = 0, total = 0;
    bool memOk = true;
    for (u64 pool = 0; pool < 4; pool++) {
        u64 u = 0, t = 0;
        if (R_FAILED(svcGetSystemInfo(&t, 0, INVALID_HANDLE, pool)) || R_FAILED(svcGetSystemInfo(&u, 1, INVALID_HANDLE, pool))) memOk = false;
        used += u; total += t;
    }
    if (memOk) { s.ramUsedMb = (int)(used >> 20); s.ramTotalMb = (int)(total >> 20); }

    readExtras(s);
    if (!readCtx()) return memOk;
    auto& st = g_ctx.stable;  // fixed layout, safe with any hoc-clk version
    static const int mods[MOD_COUNT] = {HocClkModule_CPU, HocClkModule_GPU, HocClkModule_MEM};
    for (int k = 0; k < MOD_COUNT; k++) {
        s.mod[k].mhz = mhz(st.realFreqs[mods[k]]);
        s.mod[k].targetMhz = mhz(st.freqs[mods[k]]);
        s.mod[k].overrideMhz = mhz(st.overrideFreqs[mods[k]]);
    }
    // partLoad is in per-mille, except FAN (%) and BAT (milli-percent)
    s.mod[MOD_CPU].loadPct = st.partLoad[HocClkPartLoad_CPUMax] / 10.0f;
    { float own = cpuLoadPct(); if (own >= 0) s.mod[MOD_CPU].loadPct = own; }  // hoc reports 0 when its governor is off
    s.mod[MOD_GPU].loadPct = st.partLoad[HocClkPartLoad_GPU] / 10.0f;
    s.mod[MOD_RAM].loadPct = st.partLoad[HocClkPartLoad_EMC] / 10.0f;
    s.fanPct = (int)st.partLoad[HocClkPartLoad_FAN];
    s.batteryPct = st.partLoad[HocClkPartLoad_BAT] / 1000.0f;
    // voltages in microvolts, battery in millivolts
    s.mod[MOD_CPU].mv = (int)(st.voltages[HocClkVoltage_CPU] / 1000);
    s.mod[MOD_GPU].mv = (int)(st.voltages[HocClkVoltage_GPU] / 1000);
    s.vdd2Mv = (int)(st.voltages[HocClkVoltage_EMCVDD2] / 1000);
    s.vddqMv = (int)(st.voltages[HocClkVoltage_EMCVDDQ] / 1000);
    s.socMv = (int)(st.voltages[HocClkVoltage_SOC] / 1000);
    // Battery voltage: the index moved between hoc-clk versions, so take the value that looks like a Li-ion cell (mV).
    s.batteryMv = -1;
    for (int i = HocClkVoltage_Battery; i < HocClkVoltageStable_EnumMax; i++) {
        u32 v = st.voltages[i];
        if (v >= 3000 && v <= 4600) { s.batteryMv = (int)v; break; }
        if (v >= 3000000 && v <= 4600000) { s.batteryMv = (int)(v / 1000); break; }
    }
    // temperatures in milli-degrees
    s.tSoc = st.temps[HocClkThermalSensor_SOC] / 1000.0f;
    s.tPcb = st.temps[HocClkThermalSensor_PCB] / 1000.0f;
    s.tSkin = st.temps[HocClkThermalSensor_Skin] / 1000.0f;
    s.tBat = st.temps[HocClkThermalSensor_Battery] / 1000.0f;
    s.tCpu = st.temps[HocClkThermalSensor_CPU] / 1000.0f;
    s.tGpu = st.temps[HocClkThermalSensor_GPU] / 1000.0f;
    s.powerNowMw = st.power[HocClkPowerSensor_Now];
    s.powerAvgMw = st.power[HocClkPowerSensor_Avg];
    s.hasPower = true;
    s.appTid = g_ctx.applicationId;
    // home menu (qlaunch 0100000000001000) and other system titles are not games
    if (s.appTid == HOCCLK_GLOBAL_PROFILE_TID || s.appTid < 0x0100000000010000ULL) s.appTid = 0;
    s.mode = profileName(g_ctx.profile);
    if (g_full) {
        float d = g_ctx.temps[HocClkThermalSensor_DRAM] / 1000.0f;
        if (d > 5 && d < 120) s.tDram = d;  // raw MR4 value is not a real temperature on some versions
        if (g_ctx.isSaltyNXInstalled && s.appTid && g_ctx.fps > 0 && g_ctx.fps < 250) s.fps = g_ctx.fps;  // 254/255 = no data
        s.rebootRequired = g_ctx.rebootRequired;
        if (s.appTid && g_ctx.resolutionHeight >= 200 && g_ctx.resolutionHeight <= 2160) s.renderHeight = g_ctx.resolutionHeight;
        u32 hz = g_ctx.realFreqs[HocClkModule_Display];
        if (hz >= 20 && hz <= 240) s.refreshHz = (int)hz;
        u32 word = st.overrideFreqs[HocClkModule_Governor];
        if (!word) word = govProfileWord(g_ctx.applicationId, g_ctx.profile);
        s.gov[0] = GovernorStateCpu(word) == ComponentGovernor_Enabled;
        s.gov[1] = GovernorStateGpu(word) == ComponentGovernor_Enabled;
    }
    return true;
}

bool platFreqs(Module m, std::vector<uint32_t>& out) {
    out.clear();
    if (!hocConnect()) return false;
    if (!g_freqCount[m]) {
        u32 n = 0;
        if (R_FAILED(hocclkIpcGetFreqList(hocModule(m), g_freqHz[m], HOCCLK_FREQ_LIST_MAX, &n)) || n > HOCCLK_FREQ_LIST_MAX) return false;
        g_freqCount[m] = n;
    }
    for (u32 i = 0; i < g_freqCount[m]; i++) out.push_back(mhz(g_freqHz[m][i]));
    return true;
}

bool platGetProfile(uint64_t tid, Profile& p) {
    if (!hocConnect() || !g_full) return false;
    HocClkTitleProfileList l;
    if (R_FAILED(hocclkIpcGetProfiles(tid ? tid : HOCCLK_GLOBAL_PROFILE_TID, &l))) return false;
    for (int m = 0; m < MODE_COUNT; m++)
        for (int k = 0; k < MOD_COUNT; k++) p.mhz[m][k] = l.mhzMap[hocProfile(m)][hocModule((Module)k)];
    return true;
}

bool platSetProfile(uint64_t tid, const Profile& p) {
    if (!hocConnect() || !g_full) return false;  // never write with a struct layout we don't know
    u64 t = tid ? tid : HOCCLK_GLOBAL_PROFILE_TID;
    HocClkTitleProfileList l;
    if (R_FAILED(hocclkIpcGetProfiles(t, &l))) return false;  // keep governor/display entries as they are
    for (int m = 0; m < MODE_COUNT; m++)
        for (int k = 0; k < MOD_COUNT; k++) l.mhzMap[hocProfile(m)][hocModule((Module)k)] = p.mhz[m][k];
    return R_SUCCEEDED(hocclkIpcSetProfiles(t, &l));
}

bool platOverride(Module m, uint32_t mhzVal) {
    if (!hocConnect()) return false;
    u32 hz = 0;
    if (mhzVal) {
        std::vector<uint32_t> l;
        if (!platFreqs(m, l)) return false;
        for (u32 i = 0; i < g_freqCount[m]; i++) if (mhz(g_freqHz[m][i]) == mhzVal) hz = g_freqHz[m][i];
        if (!hz) return false;
    }
    return R_SUCCEEDED(hocclkIpcSetOverride(hocModule(m), hz));
}

// Reads the controllers straight from hid shared memory. We never call padConfigureInput /
// hidSetSupportedNpadStyleSet: from a background process that would change input for the game.
static u64 readButtons() {
    u64 b = 0;
    HidNpadHandheldState hh;
    if (hidGetNpadStatesHandheld(HidNpadIdType_Handheld, &hh, 1)) b |= hh.buttons;
    for (int id = HidNpadIdType_No1; id <= HidNpadIdType_No4; id++) {
        HidNpadFullKeyState fk;
        if (hidGetNpadStatesFullKey((HidNpadIdType)id, &fk, 1)) b |= fk.buttons;
        HidNpadJoyDualState jd;
        if (hidGetNpadStatesJoyDual((HidNpadIdType)id, &jd, 1)) b |= jd.buttons;
    }
    return b;
}

// Used while the lock screen is being skipped. HOME is not part of these states, so the virtual
// controller is never taken for a person. Several samples: a short tap between two looks still counts.
static bool g_inputHid = false;

bool platUserInput() {
    if (!g_inputHid) {
        if (R_FAILED(hidInitialize())) return false;
        hidInitializeTouchScreen();
        g_inputHid = true;
    }
    static HidNpadHandheldState hh[16];
    static HidNpadFullKeyState fk[16];
    static HidNpadJoyDualState jd[16];
    for (size_t i = 0, n = hidGetNpadStatesHandheld(HidNpadIdType_Handheld, hh, 16); i < n; i++)
        if (hh[i].buttons) return true;
    for (int id = HidNpadIdType_No1; id <= HidNpadIdType_No8; id++) {
        for (size_t i = 0, n = hidGetNpadStatesFullKey((HidNpadIdType)id, fk, 16); i < n; i++)
            if (fk[i].buttons) return true;
        for (size_t i = 0, n = hidGetNpadStatesJoyDual((HidNpadIdType)id, jd, 16); i < n; i++)
            if (jd[i].buttons) return true;
    }
    HidTouchScreenState touch = {};
    return hidGetTouchScreenStates(&touch, 1) && touch.count > 0;
}

void platUserInputEnd() {
    if (g_inputHid) { hidExit(); g_inputHid = false; }
}

void platPairWatch(bool on) {
    if (on && !g_hid) {
        Result rc = hidInitialize();
        if (R_FAILED(rc)) { platLog("pair: hidInitialize failed 0x%x", rc); return; }
        g_hid = true;
        platLog("pair: watching buttons");
    }
    if (on && !g_padWatch) g_prevButtons = readButtons();
    g_padWatch = on && g_hid;
    if (!on && g_hid) { hidExit(); g_hid = false; }  // release hid while nobody pairs
}

bool platPairComboPressed() {
    if (!g_padWatch) return false;
    u64 b = readButtons();
    bool pressed = (b & HidNpadButton_ZL) && (b & HidNpadButton_ZR) && (b & HidNpadButton_Minus) && !(g_prevButtons & HidNpadButton_Minus);
    if (b != g_prevButtons && (b & (HidNpadButton_ZL | HidNpadButton_ZR | HidNpadButton_Minus))) platLog("pair: buttons 0x%llx", (unsigned long long)b);
    g_prevButtons = b;
    return pressed;
}

bool platRandom(void* buf, size_t len) {
    randomGet(buf, len);  // kernel entropy
    return true;
}

const char* platSdRoot() { return ""; }

uint64_t platUptimeMs() { return armTicksToNs(armGetSystemTick()) / 1000000ULL; }
void platSdCommit() { fsdevCommitDevice("sdmc"); }

bool platSdReady() {
    static u64 since = 0, upAt = 0;
    u64 now = platUptimeMs();
    if (!since) since = now;
    if (!upAt && hocConnect()) upAt = now;
    return (upAt && now - upAt > 1500) || now - since > 15000;
}

uint32_t platMaxRamKhz() {
    if (R_FAILED(clkrstInitialize())) return 0;
    u32 max = 0, rates[64];
    s32 n = 0;
    PcvClockRatesListType type;
    PcvModuleId id;
    ClkrstSession s;
    if (R_SUCCEEDED(pcvGetModuleId(&id, PcvModule_EMC)) && R_SUCCEEDED(clkrstOpenSession(&s, id, 3))) {
        if (R_SUCCEEDED(clkrstGetPossibleClockRates(&s, rates, 64, &type, &n)) && type == PcvClockRatesListType_Discrete)
            for (s32 i = 0; i < n && i < 64; i++) if (rates[i] > max) max = rates[i];
        clkrstCloseSession(&s);
    }
    clkrstExit();
    return max / 1000;
}

void platLog(const char* fmt, ...) {
    // Appends to /config/swmon/log.txt, one older file is kept past 64 KB.
    static bool trimmed = false;
    const char* path = "/config/swmon/log.txt";
    if (!trimmed) {
        trimmed = true;
        FILE* t = fopen(path, "rb");
        if (t) { fseek(t, 0, SEEK_END); long sz = ftell(t); fclose(t); if (sz > 65536) { const char* old = "/config/swmon/log.old.txt"; remove(old); rename(path, old); } }
    }
    FILE* f = fopen(path, "ab");
    if (!f) return;
    time_t now = (time_t)(platNowMs() / 1000);
    struct tm tmv; gmtime_r(&now, &tmv);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d ", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

// ---- Atmosphere cheats: a minimal dmnt:cht client (command ids and layouts from
// Atmosphere stratosphere/dmnt/source/cheat/dmnt_cheat_service.hpp and dmnt_cheat_types.hpp).
// We open a session per request and close it right away, so EdiZon and others are not crowded out.
// We never call ForceOpenCheatProcess: if dmnt did not attach to the game by itself,
// there is no cheat file for this build and we report an empty list.
namespace {
struct DmntMeta {
    u64 processId, programId;
    u64 extents[4][2];
    u8 moduleId[0x20];
};
static_assert(sizeof(DmntMeta) == 0x70, "CheatProcessMetadata");
struct DmntEntry {
    bool enabled;
    u32 id;
    char name[0x40];
    u32 numOpcodes;
    u32 opcodes[0x100];
};
static_assert(sizeof(DmntEntry) == 0x44C, "CheatEntry");
constexpr u32 kDmntMaxCheats = 0x80;

struct Dmnt {
    Service s{};
    bool ok = false;
    Dmnt() { ok = R_SUCCEEDED(smGetService(&s, "dmnt:cht")); }
    ~Dmnt() { if (ok) serviceClose(&s); }
};
}  // namespace

CheatResult platCheats(uint64_t appTid, CheatList& out, std::string& err) {
    out = CheatList();
    if (!appTid) return CHEAT_OK;
    out.tid = appTid;
    Dmnt d;
    if (!d.ok) { err = "dmnt:cht is not available (Atmosphere cheats disabled?)"; return CHEAT_UNAVAILABLE; }
    u8 has = 0;
    if (R_FAILED(serviceDispatchOut(&d.s, 65000, has))) { err = "dmnt:cht HasCheatProcess failed"; return CHEAT_UNAVAILABLE; }
    if (!has) return CHEAT_OK;  // dmnt not attached: no cheat file for this build
    DmntMeta meta;
    if (R_FAILED(serviceDispatchOut(&d.s, 65002, meta))) { err = "dmnt:cht GetCheatProcessMetadata failed"; return CHEAT_UNAVAILABLE; }
    if (meta.programId != appTid) return CHEAT_OK;  // attached to something else (game just changed)
    u64 bid = 0;
    for (int i = 0; i < 8; i++) bid = (bid << 8) | meta.moduleId[i];
    out.bid = bid;
    out.hasBid = true;
    const u32 chunk = 16;
    DmntEntry* buf = new (std::nothrow) DmntEntry[chunk];
    if (!buf) { err = "out of memory"; return CHEAT_UNAVAILABLE; }
    for (u64 offset = 0; offset < kDmntMaxCheats;) {
        u64 n = 0;
        Result rc = serviceDispatchInOut(&d.s, 65201, offset, n,
            .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
            .buffers = {{buf, sizeof(DmntEntry) * chunk}});
        if (R_FAILED(rc)) { delete[] buf; err = "dmnt:cht GetCheats failed"; return CHEAT_UNAVAILABLE; }
        for (u64 i = 0; i < n && i < chunk; i++) {
            Cheat c;
            c.id = buf[i].id;
            c.enabled = buf[i].enabled;
            c.master = buf[i].id == 0;  // Atmosphere keeps the master cheat ({...}) in slot 0
            buf[i].name[sizeof(buf[i].name) - 1] = 0;
            c.name = buf[i].name;
            out.cheats.push_back(c);
        }
        if (n < chunk) break;
        offset += n;
    }
    delete[] buf;
    return CHEAT_OK;
}

CheatResult platCheatSet(uint64_t appTid, uint32_t id, bool enabled, std::string& err) {
    CheatList l;
    if (!appTid) { err = "no game is running"; return CHEAT_NOT_FOUND; }
    CheatResult r = platCheats(appTid, l, err);
    if (r != CHEAT_OK) return r;
    for (auto& c : l.cheats) {
        if (c.id != id) continue;
        if (c.master) return CHEAT_MASTER;
        if (c.enabled == enabled) return CHEAT_OK;  // ToggleCheat flips, so do nothing
        Dmnt d;
        if (!d.ok || R_FAILED(serviceDispatchIn(&d.s, 65203, id))) { err = "dmnt:cht ToggleCheat failed"; return CHEAT_UNAVAILABLE; }
        return CHEAT_OK;
    }
    err = "no cheat with this id";
    return CHEAT_NOT_FOUND;
}
