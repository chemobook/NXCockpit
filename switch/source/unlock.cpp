#include "unlock.hpp"
#include "core.hpp"
#include "store.hpp"

#include <cstdio>
#include <sys/stat.h>

namespace unlock {
namespace {

const char* kOn = "/config/swmon/unlock.on";
const char* kOnce = "/config/swmon/unlock.once";

// Times since the console started. The lock screen shows up after about 20 s, darkens some 13 s later
// (the first press then only lights it) and sleeps a couple of minutes after that.
const uint64_t kNotABoot = 90000;  // swmon started by hand long after the start: do nothing
const uint64_t kFirst = 18000, kEvery = 5000, kLast = 60000;
const int kPresses = 4;            // one to light a dark screen, three for "press the same button three times"

bool g_on = false, g_open = false;
uint64_t g_next = 0;
int g_rounds = 0;

bool exists(const char* p) {
    struct stat st;
    return stat(sdPath(p).c_str(), &st) == 0;
}

bool touch(const char* p) {
    mkdirs("/config/swmon");
    FILE* f = fopen(sdPath(p).c_str(), "wb");
    bool ok = f && !fclose(f);
    platSdCommit();
    return ok;
}

void finish(const char* why) {
    cancel();
    platLog("unlock: done after %d rounds (%s)", g_rounds, why);
}

// Somebody is at the console: from here a HOME press would throw them out of whatever they opened.
bool userIsHere() {
    if (!platUserInput()) return false;
    finish("the controls are in use");
    return true;
}

}  // namespace

bool enabled() { return exists(kOn); }
bool active() { return g_on; }

bool setEnabled(bool on) {
    if (on) return touch(kOn);
    remove(sdPath(kOn).c_str());
    platSdCommit();
    return !exists(kOn);
}

void armOnce() { touch(kOnce); }

void begin(bool trial) {
    bool once = exists(kOnce);
    if (once) { remove(sdPath(kOnce).c_str()); platSdCommit(); }
    g_on = platUptimeMs() < kNotABoot && (once || trial || enabled());
    g_next = kFirst;
    g_rounds = 0;
    if (g_on) platLog("unlock: will press HOME (%s)", once ? "restart over Wi-Fi" : trial ? "trial start" : "switched on");
}

void step() {
    if (!g_on) return;
    uint64_t now = platUptimeMs();
    if (userIsHere()) return;
    if (now < g_next) return;
    if (platAppRunning()) return finish("a game is running");
    if (!g_open) {
        if (!platPadOpen()) return finish("no virtual controller");
        g_open = true;
        platSleepMs(600);  // the system takes a moment to notice a new controller
    }
    for (int i = 0; i < kPresses; i++) {
        if (userIsHere()) return;
        if (!platPadHome(true)) return finish("press failed");
        platSleepMs(80);
        platPadHome(false);
        platSleepMs(150);
    }
    g_rounds++;
    g_next = platUptimeMs() + kEvery;
    if (g_next > kLast) finish("end of the start window");
}

void cancel() {
    if (g_on) platUserInputEnd();
    if (g_open) platPadClose();
    g_open = false;
    g_on = false;
}

}  // namespace unlock
