// swmon: shared data types and the platform interface.
// platform_nx.cpp implements it on the Switch (libnx + Horizon OC hoc:clk),
// host/platform_host.cpp implements it with fake data for testing on a computer.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#define SWMON_VERSION "0.8.4"
#define SWMON_API 1
#define SWMON_HTTP_PORT 8765
#define SWMON_BEACON_PORT 8766

enum Module { MOD_CPU = 0, MOD_GPU = 1, MOD_RAM = 2, MOD_COUNT = 3 };

// Horizon OC profiles that a user can set (HocClkProfile without the "charging" marker).
enum Mode { MODE_HANDHELD = 0, MODE_CHARGING_USB, MODE_CHARGING_OFFICIAL, MODE_DOCKED, MODE_COUNT };
extern const char* const kModeNames[MODE_COUNT];

struct Info {
    std::string name = "Switch", model = "unknown", soc = "unknown";
    std::string fw, ams;
    bool hocRunning = false;
    std::string hocVersion;
    uint32_t hocApi = 0;
    bool kipLoaded = false;
    uint32_t kipVersion = 0;
};

struct Hw {
    bool valid = false;
    int speedo[3] = {0, 0, 0};  // cpu, gpu, soc
    int iddq[3] = {0, 0, 0};
    int dramId = -1;
    bool dram8gb = false;
    int waferX = 0, waferY = 0;
};

// One connected controller. Battery is the 0-4 step Horizon reports (approximate for third-party pads).
struct Pad {
    int player = 0;  // 1-8, 0 = attached to the console (handheld)
    const char* type = "other";  // pro, handheld, joycons, joy_left, joy_right
    int conn = -1;               // 1 bluetooth, 2 rail, 3 usb, -1 unknown
    int battery = -1;            // 0-4
    bool charging = false;
};

// A value that may be unknown is stored with has* flags and written as null.
struct ModState {
    uint32_t mhz = 0, targetMhz = 0, overrideMhz = 0;
    float loadPct = -1;  // <0 unknown
    int mv = -1;         // <0 unknown
};

struct State {
    uint64_t tMs = 0;
    std::string mode = "handheld";
    uint64_t appTid = 0;  // 0 = home menu
    ModState mod[MOD_COUNT];
    int ramUsedMb = -1, ramTotalMb = -1, vdd2Mv = -1, vddqMv = -1, socMv = -1;
    float tSoc = -999, tPcb = -999, tSkin = -999, tBat = -999, tCpu = -999, tGpu = -999, tDram = -999;
    int fanPct = -1;
    int powerNowMw = 0, powerAvgMw = 0;
    bool hasPower = false;
    float batteryPct = -1;
    int batteryMv = -1;
    int fps = -1;
    bool rebootRequired = false;
    std::vector<Pad> pads;
    int charger = -1;                    // psm: 0 none, 1 enough power, 2 low power, 3 not supported
    int netType = -1, wifiBars = -1;     // nifm: 1 Wi-Fi, 2 cable; bars 0-3
    int renderHeight = -1, refreshHz = -1;
    int usb30 = -1, usb30Saved = -1;     // forced USB 3.0: running value, value in system_settings.ini
    int autostart = -1;                  // swmon's own flags/boot2.flag: starts with the console
    int gov[2] = {-1, -1};  // Horizon OC governor for CPU, GPU: 1 on, 0 off, -1 unknown
};

struct Profile {  // MHz, 0 = not set
    uint32_t mhz[MODE_COUNT][MOD_COUNT] = {};
};

// Identity of the console and its parts: serial numbers, addresses, cards. Read only when asked for,
// and only by a paired client. Values are strings; a value the system does not give is left out.
struct DevSection {
    std::string id;       // console, battery, sd, emmc, pad
    int player = -1;      // pad sections only
    std::string type;     // pad sections only, as in Pad::type
    std::vector<std::pair<std::string, std::string>> rows;
    void add(const char* key, const std::string& v) { if (!v.empty()) rows.emplace_back(key, v); }
};

// Atmosphere cheats (dmnt:cht) of the running game.
struct Cheat {
    uint32_t id = 0;
    std::string name;
    bool enabled = false, master = false;
};
struct CheatList {
    uint64_t tid = 0;      // 0 = no game running
    uint64_t bid = 0;      // first 8 bytes of the main NSO build id, big-endian as in cheat file names
    bool hasBid = false;   // false = dmnt is not attached (no cheat file for this build)
    std::vector<Cheat> cheats;
};
enum CheatResult { CHEAT_OK = 0, CHEAT_UNAVAILABLE, CHEAT_NOT_FOUND, CHEAT_MASTER };

// ---- platform
bool platInit();
void platExit();
uint64_t platNowMs();            // wall clock, ms since epoch
uint64_t platMonoMs();           // monotonic
uint32_t platIpv4();             // network byte order, 0 if no network
void platNetReset();             // restart the socket service (all sockets must be closed)
void platSleepMs(int ms);
// Console power state (psc). Down = going to sleep or shutting down: release sockets and services, then ack.
enum class Power { None, Down, Up, Off };
Power platPowerPoll();
void platPowerRelease();         // drop controller services before Down is acknowledged
void platPowerAck();
void platShutdown();             // shutdown or reboot: release everything, ack, end the process
void platInfo(Info& out);
bool platHw(Hw& out);
std::vector<DevSection> platDevice(bool docked);
bool platState(State& out);
bool platFreqs(Module m, std::vector<uint32_t>& outMhz);
bool platGetProfile(uint64_t tid, Profile& out);  // tid 0 = global
bool platSetProfile(uint64_t tid, const Profile& p);
bool platOverride(Module m, uint32_t mhz);         // 0 = remove
// Temporary governor switch (CPU, GPU): 1 on, 0 off. Both -1 = back to what the profiles say.
bool platGovernor(int cpu, int gpu);
// Writes usb30_force_enabled to /atmosphere/config/system_settings.ini (backup first). Needs a reboot.
bool platUsb30(bool on);
// Asks the system to restart or turn off, the same orderly way the power menu does.
bool platPower(bool reboot);
// Creates or removes swmon's own boot2.flag. Takes effect at the next boot.
bool platAutostart(bool on);
// A virtual controller that only ever presses HOME (see unlock.hpp).
bool platAppRunning();
bool platPadOpen();
bool platPadHome(bool down);
void platPadClose();
// A button, a stick or the screen is being used. Our own HOME presses do not count.
bool platUserInput();
void platUserInputEnd();
void platPairWatch(bool on);                       // start/stop reading buttons
bool platPairComboPressed();                       // ZL+ZR held and Minus pressed
CheatResult platCheats(uint64_t appTid, CheatList& out, std::string& err);  // appTid from State, 0 = none
CheatResult platCheatSet(uint64_t appTid, uint32_t id, bool enabled, std::string& err);  // no-op if already in that state
bool platRandom(void* buf, size_t len);
uint64_t platUptimeMs();         // since the console started
uint32_t platMaxRamKhz();        // highest RAM clock the system offers, 0 if unknown
bool platSdReady();              // Horizon OC is up, or had long enough to read its files
void platSdCommit();
const char* platSdRoot();                          // "" on Switch, "./sdroot" on host
void platLog(const char* fmt, ...);
