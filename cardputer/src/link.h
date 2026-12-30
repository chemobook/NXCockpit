// Talks to swmon (see ../../PROTOCOL.md) in its own thread: finds the console, keeps the live
// WebSocket, sends the few requests that change something. Plain BSD sockets, so the same code
// runs on the Cardputer (lwIP) and in the computer simulator.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Unit { int mhz = 0, targetMhz = 0, overrideMhz = 0, mv = -1; float load = -1; };

struct PadInfo { int player = 0, battery = -1; std::string type, conn; bool charging = false; };

struct Live {
    std::string mode = "handheld", tid;  // tid empty = home menu
    Unit cpu, gpu, ram;
    int ramUsed = -1, ramTotal = -1, vdd2 = -1, vddq = -1, socMv = -1;
    float tCpu = -999, tGpu = -999;
    float tSoc = -999, tPcb = -999, tSkin = -999, tBat = -999, tDram = -999;
    int fan = -1, fps = -1, batMv = -1;
    float batPct = -1, powerW = 0, powerAvgW = 0;
    bool hasPower = false;
    std::vector<PadInfo> pads;
    bool extras = false;                   // swmon 0.4.0 or newer
    std::string charger, net;              // "" = unknown
    int wifiBars = -1, renderHeight = -1, refreshHz = -1, usb30 = -1, usb30Saved = -1, autostart = -1, unlock = -1;
    std::string uvTrial;    // "", "armed", "running"
    int gov[2] = {-1, -1};  // CPU, GPU governor: 1 on, 0 off, -1 swmon does not say
};

// Undervolt (swmon 0.6.0): values as they are on the SD card, and the one-boot trial.
struct UvParam { std::string key; int value = 0, lo = 0, hi = 0, step = 1, maxStep = 1, risk = 1;
    // Horizon OC's own value and the one from before NXCockpit, when swmon knows them
    bool hasDef = false, hasOrig = false; int def = 0, orig = 0;
    // swmon 0.7.0: the only values allowed (empty = lo..hi in steps) and the usual value of this memory chip
    std::vector<int> values; bool hasRec = false; int rec = 0; };
struct UvChange { std::string key; int from = 0, to = 0; };
struct Uv {
    bool known = false, old = false;  // old: this swmon has no undervolt
    std::string reason;               // "" = can be changed, else why not
    std::vector<UvParam> params;      // voltages
    std::vector<UvParam> ram;         // memory, empty with an older swmon or on Erista
    std::string trial;                // "", "armed", "running"
    std::vector<UvChange> changes;
};

struct Cheat { int id; std::string name; bool on, master; };

enum class Conn { Offline, Searching, Online };
enum class Pair { None, Waiting, Ok, Failed };

struct Shared {
    Conn conn = Conn::Offline;
    Pair pair = Pair::None;
    std::string ip, name, model, soc, fw, ams, hoc, swmon, token, combo, found;  // found: manual, beacon, mdns, saved, scan
    bool hocRunning = false, paired = false;
    Live live;
    uint32_t seq = 0;  // grows with every live sample
    std::vector<int> freqs[3];
    int profile[4][3] = {};  // [handheld, charging_usb, charging_official, docked][cpu,gpu,ram]
    int global[4][3] = {};   // the global profile, what a game without its own clock runs on
    bool profileOk = false;
    Uv uv;
    std::vector<Cheat> cheats;
    bool cheatsOk = false, hasCheatBuild = true;
    std::string notice;  // one-shot message for the screen: "ok:..." or an error code
};

extern const char* const kModes[4];

void linkStart();
void linkNetwork(bool up, const std::string& localIp);  // Wi-Fi is ready
void linkTarget(const std::string& manualIp, const std::string& lastIp);
void linkToken(const std::string& token);
Shared linkGet();                                // copy of the current state
std::string linkTakeNotice();
void linkPair(const std::string& clientName);
void linkUnpair();
void linkOverride(int module, int mhz);          // 0 = remove
void linkOverrideClear(const char* notice = "ok:reset");
void linkGovernor(int unit, bool on);           // 0 CPU, 1 GPU, temporary
void linkGovernorReset();                     // both back to what the profiles say
void linkGovernorKeep(int unit, bool on);      // the same as linkGovernor, without a notice
void linkUnlock(bool on);                    // swmon passes the lock screen after every start
void linkAutostart(bool on);                 // swmon starts with the console, from the next boot
void linkUsb30(bool on);                     // saved on the SD card, applies after reboot
void linkPower(bool reboot);                // false = turn the console off
void linkSaveProfile(int module, int mhz, const std::string& tid, const std::string& mode);  // tid "" = global
void linkSnapshot();
void linkWatchCheats(bool on);
void linkWatchUv(bool on);                     // read the undervolt settings while its page is open
void linkUvTry(const std::vector<UvChange>& changes);
void linkUvKeep();
void linkUvCancel();
void linkSetCheat(int id, bool on);
