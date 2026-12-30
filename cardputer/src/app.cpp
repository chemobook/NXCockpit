#include "app.h"
#include "config.h"
#include "fonts.h"
#include "link.h"
#include "names.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace {
// ---------------------------------------------------------------- look
constexpr uint32_t BG = 0x0D1117, PANEL = 0x181E28, BAR = 0x1E2634, SEL = 0x26344F, GRID = 0x28303E,
                   T1 = 0xECEFF3, T2 = 0x969EAA, T3 = 0x5F6876, CPU = 0x338CED, GPU = 0x9887EF, RAM = 0x00A888,
                   TEMP = 0xE76624, FAN = 0xE24D8B, PWR = 0xD28E05, OK = 0x0AAC23, BAD = 0xEB6263;
const uint32_t kUnitColor[3] = {CPU, GPU, RAM};

struct Font { lgfx::PointerWrapper data; lgfx::VLWfont f; void load(const uint8_t* p, size_t n) { data.set(p, n); f.loadFont(&data); } };
Font fS, fM, fB, fT, fXL;
int levels(int p);

// System page: the cursor walks over the things that can be pressed; 0 = the game screen above them.
enum SysItem { SYS_GAME, SYS_USB, SYS_REBOOT, SYS_OFF, SYS_AUTO, SYS_COUNT };
int sysView(int item) { return item == SYS_GAME ? 0 : item < SYS_AUTO ? 1 : 2; }

enum Page { OVER, PCPU, PGPU, PRAM, PSYS, PSENS, PPROFILE, PCHEATS, PPADS, PUV, PMEM, PSET, PAGES };  // keys 1-9 follow this order; 0 settings, U undervolt, M memory
enum Screen { MAIN, LANG, MODE, SCAN, TEXT, APINFO, PAIRING, CONFIRM, HELP, ABOUT };
enum Setting { S_LANG, S_VIEW, S_MODE, S_NET, S_APPASS, S_IP, S_PAIR, S_UNLOCK, S_BRIGHT, S_SNAP, S_ABOUT, S_COUNT };

Platform* P;
Settings cfg;
Shared sh;
Screen screen = MAIN, confirmBack = MAIN;
int page = OVER, level = 0, cursor = 0, cursorHelp = 0, window = 0, pending[3] = {0, 0, 0};
bool paused = false, wizard = false;
bool govByHand[2] = {false, false};  // governor switched with G since start
std::string textTitle, textValue, confirmText, toast;
bool textSecret = false;
std::function<void(const std::string&)> textDone;
std::function<void()> confirmDone;
uint32_t toastUntil = 0, toastColor = OK, guardAt = 0;
std::vector<WifiNet> nets;
bool scanning = false;

constexpr int HIST = 300;
enum Series { H_CPU, H_GPU, H_RAM, H_TEMP, H_FAN, H_POWER, H_TCPU, H_TGPU, H_MCPU, H_MGPU, H_MRAM, H_COUNT };
float hist[H_COUNT][HIST];
int histLen = 0;
uint32_t histSeq = 0;
std::map<std::string, int> uvEdit;  // undervolt sliders moved but not yet tried
std::string uvSeen;                 // last trial state announced
bool uvCancelRunning = false;
float tMax[3] = {-999, -999, -999};  // SoC, CPU, GPU: the highest seen since start or since R

const char* tr(const char* en, const char* ru) { return cfg.ru ? ru : en; }
void say(const std::string& s, uint32_t color = OK, int ms = 3000) { toast = s; toastColor = color; toastUntil = P->ms() + ms; }
void store() { P->save(cfg); }

const char* pageName(int p) {
    switch (p) {
        case OVER: return tr("Overview", "Обзор");
        case PCPU: return tr("CPU", "ЦП");
        case PGPU: return tr("GPU", "ГП");
        case PRAM: return tr("RAM", "ОЗУ");
        case PUV: return tr("Undervolt", "Андервольт");
        case PMEM: return tr("Memory", "Память");
        case PSENS: return tr("Sensors", "Датчики");
        case PPROFILE: return tr("Profile", "Профиль");
        case PCHEATS: return tr("Cheats", "Читы");
        case PPADS: return tr("Gamepads", "Геймпады");
        case PSYS: return tr("System", "Система");
        default: return tr("Settings", "Настройки");
    }
}
const char* modeName(const std::string& m) {
    if (m == "docked") return tr("Dock", "Док");
    if (m == "handheld") return tr("Handheld", "Портатив");
    if (m == "charging_usb") return tr("USB charge", "Заряд USB");
    return tr("Charger", "Зарядка");
}

// The clock asked from Horizon OC: the manual override; else, while the governor picks clocks, the
// ceiling from the profile (0 = unknown here); else whatever Horizon OC reports it has set.
int targetMhz(int unit) {
    const Unit& u = unit == 0 ? sh.live.cpu : unit == 1 ? sh.live.gpu : sh.live.ram;
    if (u.overrideMhz) return u.overrideMhz;
    if (unit > 1 || sh.live.gov[unit] != 1) return u.targetMhz;
    for (int m = 0; m < 4; m++)
        if (sh.profileOk && sh.live.mode == kModes[m]) {
            bool charging = m == 1 || m == 2;
            for (auto* p : {sh.profile, sh.global}) {
                if (p[m][unit]) return p[m][unit];
                if (charging && p[0][unit]) return p[0][unit];
            }
            return 0;
        }
    return 0;
}
int governor(int unit) { return unit < 2 ? sh.live.gov[unit] : 0; }

// swmon only knows the title id; names come from the built-in list, else the id is shown.
std::string gameName(const std::string& tid) {
    uint64_t id = strtoull(tid.c_str(), nullptr, 16);
    for (const GameName& g : kGames)
        if (g.tid == id) {
            std::string n = g.name;
            if (n.rfind("The Legend of ", 0) == 0) n.erase(0, 14);  // keep the part that tells the games apart
            return n;
        }
    return tid;
}

// The Cardputer's battery: its ADC jumps by several percent, so the reading is averaged and shown
// in steps of 5 that only move when the average has clearly left the step.
float ownAvg = -1;
int ownShown = -1;
uint32_t ownAt = 0;
void readOwnBattery() {
    if (ownShown >= 0 && P->ms() - ownAt < 1000) return;
    ownAt = P->ms();
    int raw = P->battery();
    if (raw < 0) return;
    ownAvg = ownAvg < 0 ? raw : ownAvg + (raw - ownAvg) * 0.05f;
    if (ownShown < 0 || fabsf(ownAvg - ownShown) >= 4) ownShown = std::min(100, ((int)lroundf(ownAvg) + 2) / 5 * 5);
}

// ---------------------------------------------------------------- actions
bool isTune(int p) { return p == PUV || p == PMEM; }  // the pages with the safe trial, expert mode only
void goPage(int p) {
    page = (p + PAGES) % PAGES;
    level = 0; cursor = 0;
    pending[0] = pending[1] = pending[2] = 0;
    uvEdit.clear();
    linkWatchCheats(page == PCHEATS);
    linkWatchUv(isTune(page));
}

void ask(const std::string& text, std::function<void()> yes) {
    confirmText = text;
    toastUntil = 0;  // an older notice must not cover the question
    confirmDone = yes;
    confirmBack = screen;
    screen = CONFIRM;
}

void openText(const std::string& title, const std::string& value, bool secret, std::function<void(const std::string&)> done) {
    textTitle = title; textValue = value; textSecret = secret; textDone = done;
    screen = TEXT;
}

void startPair() {
    screen = PAIRING;
    linkPair(APP_NAME " · Cardputer");
}

bool canChange() {
    if (sh.conn != Conn::Online) { say(tr("Not connected", "Нет связи"), BAD); return false; }
    if (!sh.paired) { ask(tr("Connected, view only. To change settings, pair once. Start now?", "Подключено только для просмотра. Чтобы менять, нужно сопряжение. Начать?"), startPair); return false; }
    return true;
}

void startScan() {
    screen = SCAN;
    cursor = 0;
    nets.clear();
    scanning = true;
    P->scanStart();
}

void finishWizard() {
    wizard = false;
    cfg.setupDone = true;
    store();
    screen = MAIN;
    goPage(OVER);
}

void useWifi() {
    store();
    P->applyWifi(cfg);
    linkTarget(cfg.manualIp, cfg.lastIp);
}

void chooseMode(bool ap) {
    cfg.apMode = ap;
    if (ap) {
        useWifi();
        screen = APINFO;
    } else if (cfg.ssid.empty() || wizard) {
        startScan();
    } else {
        useWifi();
        screen = MAIN;
    }
}

void pickNetwork(const WifiNet& n) {
    std::string ssid = n.ssid;
    auto join = [ssid](const std::string& pass) {
        cfg.ssid = ssid; cfg.pass = pass; cfg.apMode = false;
        cfg.lastIp.clear();
        useWifi();
        say(tr("Connecting…", "Подключаюсь…"));
        if (wizard) finishWizard(); else screen = MAIN;
    };
    if (n.open) join("");
    else openText(tr("Password: ", "Пароль: ") + ssid, ssid == cfg.ssid ? cfg.pass : "", true, join);
}

// Same ceilings swmon enforces (PROTOCOL.md, safety checks), so the keys never offer a refused clock.
int limitMhz(int unit) {
    if (unit == 2) return 1 << 20;
    bool dock = sh.live.mode == "docked";
    if (sh.soc == "erista") return dock ? (unit == 0 ? 2091 : 998) : (unit == 0 ? 1785 : 614);
    if (dock) return unit == 0 ? 2499 : 1267;
    if (sh.model == "lite") return unit == 0 ? 1963 : 998;
    return unit == 0 ? 2091 : 1075;
}

void stepTarget(int unit, int dir) {
    const std::vector<int>& list = sh.freqs[unit];
    if (list.empty()) { say(tr("No frequency list yet", "Списка частот пока нет"), BAD); return; }
    const Unit& u = unit == 0 ? sh.live.cpu : unit == 1 ? sh.live.gpu : sh.live.ram;
    int cur = pending[unit] ? pending[unit] : targetMhz(unit) ? targetMhz(unit) : u.mhz;
    int next = cur;
    if (dir > 0) { for (int f : list) if (f > cur) { if (f <= limitMhz(unit)) next = f; break; } }
    else { for (auto it = list.rbegin(); it != list.rend(); ++it) if (*it < cur) { next = *it; break; } }
    if (dir > 0 && next == cur) say(tr("Already the highest: ", "Выше нельзя: ") + std::to_string(cur) + tr(" MHz", " МГц"), PWR);
    pending[unit] = next;
}

void openSetting(int i) {
    switch (i) {
        case S_LANG: cfg.ru = !cfg.ru; store(); break;
        case S_VIEW: cfg.expert = !cfg.expert; store(); break;
        case S_MODE: screen = MODE; cursor = cfg.apMode; break;
        case S_NET: cfg.apMode ? (void)(screen = APINFO) : startScan(); break;
        case S_APPASS:
            openText(tr("Cardputer network password (8+)", "Пароль сети Cardputer (от 8)"), cfg.apPass, false, [](const std::string& v) {
                screen = MAIN;
                if (v.size() < 8 || v.size() > 63) { say(tr("Need 8 to 63 characters", "Нужно от 8 до 63 знаков"), BAD); return; }
                cfg.apPass = v;
                useWifi();
            });
            break;
        case S_IP:
            openText(tr("Switch IP (empty = auto)", "IP Switch (пусто = авто)"), cfg.manualIp, false, [](const std::string& v) {
                cfg.manualIp = v;
                useWifi();
                screen = MAIN;
            });
            break;
        case S_PAIR:
            if (sh.conn != Conn::Online) say(tr("Not connected", "Нет связи"), BAD);
            else if (sh.paired) ask(tr("Forget the pairing?", "Забыть сопряжение?"), [] { linkUnpair(); });
            else startPair();
            break;
        case S_UNLOCK: {
            int now = sh.live.unlock;
            if (now < 0) say(sh.conn == Conn::Online ? tr("Update swmon on the Switch", "Обнови swmon на Switch") : tr("Not connected", "Нет связи"), BAD);
            else if (canChange())
                ask(now ? tr("Stop passing the lock screen after the Switch starts? Restarts from this remote still pass it.", "Не проходить блокировку после включения? После перезагрузки с пульта она всё равно пройдётся.")
                        : tr("Pass the lock screen by itself every time the Switch starts? Anyone holding it gets straight to the menu.", "Самой проходить блокировку при каждом включении? Взявший консоль сразу попадёт в меню."),
                    [now] { linkUnlock(!now); });
            break;
        }
        case S_BRIGHT: appButton(); break;
        case S_SNAP: if (canChange()) ask(tr("Copy the current settings to a snapshot on the Switch SD card?", "Сохранить снимок настроек на SD-карту Switch?"), [] { linkSnapshot(); }); break;
        case S_ABOUT: screen = ABOUT; break;
    }
}

void sysPress(int item) {
    if (item == SYS_USB) {
        int now = sh.live.usb30Saved >= 0 ? sh.live.usb30Saved : sh.live.usb30;
        if (now >= 0 && canChange())
            ask(now ? tr("Switch to USB 2.0? Works after a restart.", "Переключить на USB 2.0? Заработает после перезагрузки.")
                    : tr("Switch to USB 3.0? Gamepads may lag. Works after a restart.", "Переключить на USB 3.0? Геймпады могут лагать. Заработает после перезагрузки."),
                [now] { linkUsb30(!now); });
    } else if (item == SYS_REBOOT || item == SYS_OFF) {
        bool reboot = item == SYS_REBOOT;
        if (canChange())
            ask(reboot ? tr("Restart the Switch? Unsaved game progress will be lost.", "Перезагрузить консоль? Несохранённое в игре пропадёт.")
                       : tr("Turn the Switch off? Unsaved game progress will be lost.", "Выключить консоль? Несохранённое в игре пропадёт."),
                [reboot] { linkPower(reboot); });
    } else if (item == SYS_AUTO) {
        int now = sh.live.autostart;
        if (now >= 0 && canChange())
            ask(now ? tr("Now the remote connects by itself. Stop that? swmon will have to be started by hand.", "Сейчас пульт подключается сам. Отключить это? swmon придётся запускать вручную.")
                    : tr("Connect the remote by itself every time the Switch is turned on?", "Подключать пульт самому при каждом включении консоли?"),
                [now] { linkAutostart(!now); });
    }
}

// ---------------------------------------------------------------- undervolt
std::string uvName(const std::string& k) {
    if (k == "cpu_uv_low") return tr("CPU level low", "ЦП ур. низ");
    if (k == "cpu_uv_high") return tr("CPU level high", "ЦП ур. верх");
    if (k == "cpu_vmin_low") return tr("CPU mV low", "ЦП мВ низ");
    if (k == "cpu_vmin_high") return tr("CPU mV high", "ЦП мВ верх");
    if (k == "cpu_uv") return tr("CPU level", "ЦП уровень");
    if (k == "cpu_vmin") return tr("CPU min mV", "ЦП мин. мВ");
    if (k == "gpu_table") return tr("GPU table", "ГП таблица");
    if (k == "gpu_offset") return tr("GPU shift mV", "ГП сдвиг мВ");
    if (k == "gpu_vmin") return tr("GPU min mV", "ГП мин. мВ");
    if (k == "ram_mhz") return tr("RAM MHz", "Частота МГц");
    if (k == "t1") return "t1 tRCD";
    if (k == "t2") return "t2 tRP";
    if (k == "t3") return "t3 tRAS";
    if (k == "t4") return "t4 tRRD";
    if (k == "t5") return "t5 tRFC";
    if (k == "t6") return "t6 tRTW";
    if (k == "t7") return "t7 tWTR";
    if (k == "t8") return "t8 tREFI";
    if (k == "vdd2") return tr("VDD2 mV", "VDD2 мВ");
    if (k == "vddq") return tr("VDDQ mV", "VDDQ мВ");
    if (k == "dvb") return "DVB";
    if (k == "soc_vmax") return tr("SoC max mV", "SoC макс мВ");
    if (k == "ram_hp") return "HP Mode";
    return k;
}
std::string uvValue(const std::string& k, int v) {
    if (k == "gpu_table") {
        const char* n[] = {nullptr, "SLT", "HiOPT", "HiOPT−15", "High UV"};
        if (v == 0) return tr("none", "нет");
        if (v > 0 && v < 5) return n[v];
    }
    if (k == "gpu_offset" && v > 0) return "+" + std::to_string(v);
    // the console counts memory clocks in kHz and memory voltages in µV
    if (k == "ram_mhz") return std::to_string(v / 1000);
    if (k == "vdd2" || k == "vddq") return std::to_string(v / 1000) + (v % 1000 ? ".5" : "");
    if (k == "soc_vmax" && !v) return tr("auto", "авто");
    if (k == "ram_hp") return v ? tr("on", "вкл") : tr("off", "выкл");
    return std::to_string(v);
}
int uvShown(const UvParam& p) { auto it = uvEdit.find(p.key); return it == uvEdit.end() ? p.value : it->second; }
const std::vector<UvParam>& uvList() { return page == PMEM ? sh.uv.ram : sh.uv.params; }
// Is v further from the console's value toward the risky side? (risk 0: either side is)
bool uvRiskier(const UvParam& p, int v) { return p.risk ? (v - p.value) * p.risk > 0 : v != p.value; }
// the shipped value, the usual one of the chip and the owner's own may be taken in one go
bool uvTooFar(const UvParam& p, int v) {
    if ((p.hasDef && v == p.def) || (p.hasOrig && v == p.orig) || (p.hasRec && v == p.rec)) return false;
    return (p.risk ? (v - p.value) * p.risk : abs(v - p.value)) > p.maxStep;
}
std::vector<UvChange> uvChanges() {
    std::vector<UvChange> out;
    for (const UvParam& p : uvList())
        if (uvShown(p) != p.value) out.push_back({p.key, p.value, uvShown(p)});
    return out;
}
bool uvSliders() { return sh.conn == Conn::Online && sh.uv.known && !sh.uv.old && sh.uv.trial.empty() && sh.uv.reason.empty() && !uvList().empty(); }

// Rows below the sliders that only move them: 0 = Horizon OC's values, 1 = as before NXCockpit,
// 2 = the usual timings of this memory chip.
std::vector<int> uvLoads() {
    bool def = false, orig = false, rec = false;
    for (const UvParam& p : uvList()) { def |= p.hasDef; orig |= p.hasOrig; rec |= p.hasRec; }
    std::vector<int> out;
    if (def) out.push_back(0);
    if (orig) out.push_back(1);
    if (rec) out.push_back(2);
    return out;
}
void uvLoad(int which) {
    bool risk = false;
    uvEdit.clear();
    for (const UvParam& p : uvList()) {
        if (which == 0 ? !p.hasDef : which == 1 ? !p.hasOrig : !p.hasRec) continue;
        int v = which == 0 ? p.def : which == 1 ? p.orig : p.rec;
        if (v != p.value) uvEdit[p.key] = v;
        risk |= p.risk && uvRiskier(p, v);
    }
    if (uvEdit.empty()) say(tr("Already like this", "Уже так и есть"));
    else if (risk) say(page == PMEM ? tr("Amber: tighter or faster than now", "Жёлтое: туже или быстрее, чем сейчас")
                                    : tr("Amber: less voltage than now", "Жёлтое: вольт меньше, чем сейчас"), PWR, 6000);
    cursor = 0;
}

void uvStep(int dir) {
    if (cursor >= (int)uvList().size()) return;
    const UvParam& p = uvList()[cursor];
    int v = uvShown(p) + dir * p.step;
    if (!p.values.empty()) {
        v = uvShown(p);
        for (int x : p.values)  // the next listed value in that direction
            if (dir > 0 ? x > uvShown(p) && (v == uvShown(p) || x < v) : x < uvShown(p) && (v == uvShown(p) || x > v)) v = x;
        if (v == uvShown(p)) return;
    }
    // a value set elsewhere may sit outside the range: it can be kept, or moved back inside
    if (v < std::min(p.lo, p.value) || v > std::max(p.hi, p.value)) return;
    if (uvTooFar(p, v)) { say(tr("One step per trial. Keep it first", "За пробу только шаг. Сначала оставь"), PWR); return; }
    uvEdit[p.key] = v;
}

void askRestart() {
    ask(tr("Restart the Switch now? Unsaved game progress will be lost.", "Перезагрузить консоль сейчас? Несохранённое в игре пропадёт."), [] { linkPower(true); });
}

void uvKey(const Key& k, char ch) {
    if (sh.conn != Conn::Online || !sh.uv.known || sh.uv.old) return;
    if (sh.uv.trial == "armed") {
        if (k.enter && canChange()) askRestart();
        if (ch == 'x' && canChange()) linkUvCancel();
        return;
    }
    if (sh.uv.trial == "running") {
        if (ch == 'k' && canChange())
            ask(tr("Keep these values for good? Only if games ran without trouble.", "Оставить эти значения навсегда? Только если игры шли без сбоев."), [] { linkUvKeep(); });
        if (ch == 'x' && canChange())
            ask(tr("Drop the trial? The old values return after a restart.", "Отменить пробу? Старые значения вернутся после перезагрузки."), [] { uvCancelRunning = true; linkUvCancel(); });
        return;
    }
    if (sh.uv.reason == "need_autostart") {
        if (k.enter && canChange()) linkAutostart(true);
        return;
    }
    if (!uvSliders()) return;
    int n = (int)uvList().size();
    std::vector<int> loads = uvLoads();
    if (k.enter && cursor >= n && cursor - n < (int)loads.size()) { uvLoad(loads[cursor - n]); return; }
    n += (int)loads.size();
    if (k.up && cursor > 0) cursor--;
    if (k.down && cursor + 1 < n) cursor++;
    if (ch == '-' || ch == '_') uvStep(-1);
    if (ch == '=' || ch == '+') uvStep(+1);
    if (ch == 'x' || k.back) uvEdit.clear();
    if (k.enter && !uvChanges().empty() && canChange())
    {
        // a jump further than one step toward less voltage (only a loaded set can do that) is named
        std::string big;
        for (const UvParam& p : sh.uv.params)
            if (page == PUV && big.empty() && (uvShown(p) - p.value) * p.risk > p.maxStep)
                big = uvName(p.key) + " " + uvValue(p.key, p.value) + " → " + uvValue(p.key, uvShown(p));
        ask(page == PMEM ? std::string(tr("Bad RAM settings can damage files. Have a backup? Try them (needs a restart)?",
                                          "Плохие настройки памяти портят файлы. Копия есть? Пробовать (нужна перезагрузка)?"))
            : big.empty() ? std::string(tr("Try these voltages? Needs a restart. The next restart brings the old ones back.",
                                           "Пробовать? Нужна перезагрузка. Следующая вернёт старые вольты."))
                          : tr("Much less voltage: ", "Сильно меньше вольт: ") + big + tr(". It may crash. Try?", ". Может зависнуть. Пробовать?"),
            [] { linkUvTry(uvChanges()); uvEdit.clear(); });
    }
}

// ---------------------------------------------------------------- drawing helpers
// Sizes are picked for the real 1.14" screen: nothing under 13 px, one topic per screen, the rest below (↓).
constexpr int TOP = 20;  // height of the top bar

void text(M5Canvas& c, Font& f, int x, int y, const std::string& s, uint32_t color, textdatum_t d = textdatum_t::top_left) {
    c.setFont(&f.f);
    c.setTextColor(color);
    c.setTextDatum(d);
    c.drawString(s.c_str(), x, y);
}
int width(M5Canvas& c, Font& f, const std::string& s) { c.setFont(&f.f); return c.textWidth(s.c_str()); }

std::string cut(M5Canvas& c, Font& f, std::string s, int w) {
    if (width(c, f, s) <= w) return s;
    while (!s.empty() && width(c, f, s + "…") > w) {
        while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    return s + "…";
}

// A name that does not fit runs sideways: it waits a second, scrolls to its end, waits, starts over.
void marquee(M5Canvas& c, int slot, Font& f, int x, int y, int w, int h, int base, const std::string& s, uint32_t color) {
    static std::string shown[2];  // 0 = page heading, 1 = selected list row
    static uint32_t since[2] = {0, 0};
    int over = width(c, f, s) - w;
    if (over <= 0) { text(c, f, x, base, s, color, textdatum_t::baseline_left); return; }
    if (s != shown[slot]) { shown[slot] = s; since[slot] = P->ms(); }
    constexpr uint32_t WAIT = 1000, STEP = 30;  // ms at each end, ms per pixel
    uint32_t t = (P->ms() - since[slot]) % (2 * WAIT + over * STEP);
    int off = t < WAIT ? 0 : std::min<int>(over, (t - WAIT) / STEP);
    c.setClipRect(x, y, w, h);
    text(c, f, x - off, base, s, color, textdatum_t::baseline_left);
    c.clearClipRect();
}

int wrap(M5Canvas& c, Font& f, int x, int y, int w, const std::string& s, uint32_t color, bool center = false) {
    std::string line, word;
    auto flush = [&] {
        text(c, f, center ? x + w / 2 : x, y, line, color, center ? textdatum_t::top_center : textdatum_t::top_left);
        y += 17;
        line.clear();
    };
    for (size_t i = 0; i <= s.size(); i++) {
        if (i < s.size() && s[i] != ' ' && s[i] != '\n') { word += s[i]; continue; }
        std::string next = line.empty() ? word : line + " " + word;
        if (width(c, f, next) > w && !line.empty()) { flush(); next = word; }
        line = next;
        word.clear();
        if (i < s.size() && s[i] == '\n') flush();
    }
    if (!line.empty()) flush();
    return y;
}

std::string num(int v, const char* unit = "") { return v < 0 ? "—" : std::to_string(v) + unit; }
std::string dec(float v, const char* unit = "") {
    if (v <= -100) return "—";
    char b[24];
    snprintf(b, sizeof b, "%.1f%s", v, unit);
    return b;
}
std::string deg(float v) { return v <= -100 ? "—" : std::to_string((int)lroundf(v)) + "°"; }
// The SoC sensor is what the 80° guard watches; the CPU and GPU sensors normally read some degrees more.
uint32_t heat(float v, bool die = false) { return v >= (die ? 85 : 80) ? BAD : v >= (die ? 75 : 70) ? PWR : T1; }

void graph(M5Canvas& c, int y, int h, int series, float lo, float hi, uint32_t color, const std::string& label, const std::string& value) {
    c.fillRoundRect(3, y, 230, h, 4, PANEL);
    text(c, fS, 9, y + 2, label, T2);
    text(c, fB, 227, y + 1, value, T1, textdatum_t::top_right);
    int gx = 8, gw = 220, gy = y + 19, gh = h - 23;
    for (int i = 0; i <= 1; i++) c.drawFastHLine(gx, gy + gh * i, gw, GRID);
    int span = window == 0 ? 60 : window == 1 ? 120 : HIST;
    int n = std::min(histLen, span), px = -1, py = 0;
    for (int i = 0; i < n; i++) {
        float v = hist[series][histLen - n + i];
        if (v <= -100) { px = -1; continue; }
        int cx = gx + gw - 1 - (n - 1 - i) * (gw - 1) / (span - 1);
        int cy = gy + gh - (int)(std::max(0.0f, std::min(1.0f, (v - lo) / (hi - lo))) * gh);
        if (px >= 0) { c.drawLine(px, py, cx, cy, color); c.drawLine(px, py + 1, cx, cy + 1, color); } else c.drawPixel(cx, cy, color);
        px = cx; py = cy;
    }
}

// A large card: label on top, one big value.
void tile(M5Canvas& c, int x, int y, int w, int h, uint32_t color, const std::string& label, const std::string& value, uint32_t ink = T1, uint32_t labelInk = T2) {
    c.fillRoundRect(x, y, w, h, 4, PANEL);
    c.fillRect(x, y + 4, 3, h - 8, color);
    text(c, fS, x + 8, y + 3, cut(c, fS, label, w - 10), labelInk);
    Font& f = width(c, fXL, value) <= w - 12 ? fXL : fT;
    text(c, f, x + 8, y + h - 2, value, ink, textdatum_t::bottom_left);
}
void tileAt(M5Canvas& c, int i, uint32_t color, const std::string& label, const std::string& value, uint32_t ink = T1, uint32_t labelInk = T2) {
    tile(c, 3 + (i % 2) * 116, TOP + 2 + (i / 2) * 57, 114, 55, color, label, value, ink, labelInk);
}

void row(M5Canvas& c, int y, const std::string& label, const std::string& value, uint32_t color, int h = 35, bool sel = false) {
    c.fillRoundRect(3, y, 230, h, 4, sel ? SEL : PANEL);
    c.fillRect(3, y + 4, sel ? 5 : 3, h - 8, color);
    int base = y + h / 2 + 6;  // label and value stand on one line
    text(c, fM, 12, base, label, sel ? T1 : T2, textdatum_t::baseline_left);
    text(c, fB, 226, base, value, T1, textdatum_t::baseline_right);  // same size as the label
}
void button(M5Canvas& c, int y, int h, const std::string& label, uint32_t color, bool sel) {
    c.fillRoundRect(3, y, 230, h, 4, sel ? color : PANEL);
    if (!sel) c.fillRect(3, y + 4, 3, h - 8, color);
    text(c, fB, 118, y + h / 2 + 6, label, sel ? BG : T1, textdatum_t::baseline_center);
}

// Text that stays readable on any fill: white with a dark shadow.
void onBar(M5Canvas& c, Font& f, int x, int y, const std::string& s, uint32_t color, textdatum_t d) {
    text(c, f, x + 1, y + 1, s, 0x000000, d);
    text(c, f, x, y, s, color, d);
}
// One line of the simple mode: a wide bar filled up to `part` (0..1), green through amber to red along
// its length, with the name, the value and the temperature of that part written inside it.
void gauge(M5Canvas& c, int y, const std::string& label, float part, const std::string& value, float temp = -999, bool die = false, uint32_t ink = T1, float mark = -1) {
    constexpr int X = 3, W = 228, H = 21;
    c.fillRect(X, y, W, H, GRID);
    int n = part < 0 ? 0 : (int)lroundf(std::min(part, 1.0f) * W);
    for (int i = 0; i < n; i++) {
        float t = (float)i / (W - 1), k = t < 0.5f ? t * 2 : t * 2 - 1;
        // darker than the accent colours, so the white text on top can be read
        uint32_t a = t < 0.5f ? 0x0B7A22 : 0x9A7400, b = t < 0.5f ? 0x9A7400 : 0xB02A2E;
        auto mix = [&](int shift) { return (uint32_t)lroundf(((a >> shift) & 255) * (1 - k) + ((b >> shift) & 255) * k) << shift; };
        uint32_t col = mix(16) | mix(8) | mix(0);
        c.drawFastVLine(X + i, y, H, col);
    }
    constexpr uint32_t MARK = 0x3CFF5A;  // uint32_t: read as RGB888
    if (mark >= 0)  // two notches, above and below the writing
        for (int my : {y, y + H - 4}) c.fillRect(X + (int)lroundf(mark * W) - 2, my, 5, 4, MARK);
    for (int dx : {X, X + W - 1}) { c.drawPixel(dx, y, BG); c.drawPixel(dx, y + H - 1, BG); }  // soft corners
    int base = y + 16;
    onBar(c, fM, X + 6, base, label, ink, textdatum_t::baseline_left);
    bool hasTemp = temp > -100;
    onBar(c, fB, hasTemp ? 184 : X + W - 6, base, value, T1, textdatum_t::baseline_right);
    if (hasTemp) onBar(c, fB, X + W - 6, base, deg(temp), heat(temp, die) == BAD ? 0xFF9A9A : heat(temp, die) == PWR ? 0xFFD23F : T1, textdatum_t::baseline_right);
}
float share(float v) { return v < 0 ? -1 : v / 100; }
float warmth(float t) { return t <= -100 ? -1 : (t - 25) / 65; }  // 25° empty, 90° full
std::string pct(float v) { return v < 0 ? "—" : std::to_string((int)lroundf(v)) + "%"; }

// How far above what Nintendo runs this console at in this mode, percent; 0 = not above it.
int overStock(int unit, int mhz) {
    static const int kStock[2][3] = {{1020, 460, 1331}, {1020, 768, 1600}};  // handheld, dock: CPU, GPU, RAM
    int stock = kStock[sh.live.mode == "docked"][unit];
    return mhz > stock ? (int)lroundf((mhz - stock) * 100.0f / stock) : 0;
}

// The clocks a unit can be set to here, for the scale of its bar and graph.
void clockRange(int unit, int& lo, int& hi) {
    lo = hi = 0;
    for (int f : sh.freqs[unit]) {
        if (f > limitMhz(unit)) continue;
        if (!lo || f < lo) lo = f;
        hi = std::max(hi, f);
    }
}

// Dots on the right edge: where you are among several screens.
void dots(M5Canvas& c, int n, int at) {
    for (int i = 0; i < n; i++) c.fillSmoothCircle(237, 77 - n * 5 + i * 10, 2, i == at ? T1 : T3);
}

void list(M5Canvas& c, int y0, int rows, const std::vector<std::pair<std::string, std::string>>& items) {
    int top = std::max(0, std::min(cursor - rows / 2, (int)items.size() - rows));
    for (int i = top; i < (int)items.size() && i < top + rows; i++) {
        int y = y0 + (i - top) * 19;
        if (i == cursor) { c.fillRoundRect(3, y, 231, 19, 4, SEL); c.fillRect(3, y, 3, 19, CPU); }
        // the value uses the same font as its label; only a long one drops to the small font
        Font& rf = width(c, fM, items[i].first) + width(c, fM, items[i].second) <= 208 ? fM : fS;
        std::string right = cut(c, rf, items[i].second, 120);
        int rw = width(c, rf, right);
        if (i == cursor) marquee(c, 1, fM, 10, y, 212 - rw, 19, y + 15, items[i].first, T1);
        else text(c, fM, 10, y + 15, cut(c, fM, items[i].first, 212 - rw), T2, textdatum_t::baseline_left);
        text(c, rf, 229, y + 15, right, T1, textdatum_t::baseline_right);
    }
    // the same dots as on the data pages: one per screenful (at most 6), the lit one follows the scroll
    int hidden = (int)items.size() - rows;
    if (hidden > 0) {
        int n = std::min(6, ((int)items.size() + rows - 1) / rows);
        dots(c, n, (top * (n - 1) + hidden / 2) / hidden);
    }
}

// A plain list to read, nothing to select: the same rows as in Settings.
void facts(M5Canvas& c, int y0, const std::vector<std::pair<std::string, std::string>>& items) {
    for (size_t i = 0; i < items.size(); i++) {
        int y = y0 + (int)i * 19;
        text(c, fM, 10, y + 15, items[i].first, T2, textdatum_t::baseline_left);
        text(c, fM, 229, y + 15, items[i].second, T1, textdatum_t::baseline_right);
    }
}

int levels(int p) { return p == OVER ? 3 : p == PSYS || p == PSENS || (p >= PCPU && p <= PRAM) ? 2 : 0; }

// A battery with its charge inside as a plain number (38 px with the knob, room for a bolt and "100").
void batteryIcon(M5Canvas& c, int x, int pct, uint32_t fill, bool charging) {
    c.drawRoundRect(x, 1, 36, 18, 3, T2);
    c.fillRect(x + 36, 7, 2, 6, T2);
    if (pct >= 0) c.fillRect(x + 2, 3, 32 * std::min(pct, 100) / 100, 14, fill);
    if (charging) {  // a lightning bolt left of the number
        constexpr uint32_t BOLT = 0xFFD23F;  // a uint32_t is read as RGB888
        c.fillTriangle(x + 6, 3, x + 2, 11, x + 5, 11, BOLT);
        c.fillTriangle(x + 4, 16, x + 8, 8, x + 5, 8, BOLT);
    }
    text(c, fS, x + (charging ? 22 : 18), 3, pct < 0 ? "—" : std::to_string(std::min(pct, 100)), T1, textdatum_t::top_center);
}

// Top bar: signal, link state, Cardputer battery, page name, console battery.
void topBar(M5Canvas& c) {
    constexpr uint32_t CELL_OK = 0x14602A, CELL_LOW = 0x8B2C2C, CELL_PLUG = 0x7A5A00;
    c.fillRect(0, 0, 240, TOP, BAR);
    int bars = !P->wifiUp() ? 0 : cfg.apMode ? 4 : P->rssi() > -55 ? 4 : P->rssi() > -65 ? 3 : P->rssi() > -75 ? 2 : 1;
    for (int i = 0; i < 4; i++) c.fillRect(3 + i * 4, 13 - i * 3, 3, 3 + i * 3, i < bars ? T1 : T3);
    bool on = sh.conn == Conn::Online;
    c.fillSmoothCircle(25, 10, 3, on ? OK : BAD);
    batteryIcon(c, 32, ownShown, ownShown >= 0 && ownShown < 20 ? CELL_LOW : CELL_OK, P->usbHost());
    if (on) {  // the console's battery; amber with a bolt while it is on a charger or in the dock
        int pct = (int)lroundf(sh.live.batPct);
        bool plugged = sh.live.mode != "handheld";
        batteryIcon(c, 198, pct, plugged ? CELL_PLUG : pct < 20 ? CELL_LOW : CELL_OK, plugged);
    }
    // the arrows stay only when there is room for them between the two batteries
    std::string title = std::string("‹ ") + pageName(page) + " ›";
    if (width(c, fB, title) > 126) title = pageName(page);
    text(c, fB, 134, 2, title, T1, textdatum_t::top_center);
}

void scrollDots(M5Canvas& c) {
    int n = levels(page) + 1;
    if (n > 1) dots(c, n, level);
}

// swmon's power figure comes from the battery fuel gauge: it is the flow into (+) or out of (-) the
// battery. It equals the console's consumption only in handheld mode without a charger.
bool onBattery() { return sh.live.mode == "handheld"; }
std::string flow(float w) {
    if (!sh.live.hasPower) return "—";
    if (onBattery()) return dec(fabsf(w), tr(" W", " Вт"));
    return (w > 0.05f ? "+" : w < -0.05f ? "−" : "") + dec(fabsf(w), tr(" W", " Вт"));
}

// ---------------------------------------------------------------- pages
void unitPage(M5Canvas& c, int unit) {
    const Unit& u = unit == 0 ? sh.live.cpu : unit == 1 ? sh.live.gpu : sh.live.ram;
    uint32_t color = kUnitColor[unit];
    float t = unit == 0 ? sh.live.tCpu : unit == 1 ? sh.live.tGpu : sh.live.tSoc;
    bool die = unit < 2 && t > -100;
    if (t <= -100) t = sh.live.tSoc;
    int lo, hi;
    clockRange(unit, lo, hi);
    if (level == 1) {  // has the clock reached the target and does it stay there
        int goal = targetMhz(unit);
        float top = std::max({hi, goal, u.mhz, 1});
        graph(c, 22, 112, H_MCPU + unit, 0, top, color, std::string(tr("Clock, MHz", "Частота, МГц")) + (goal ? tr(", target ", ", цель ") + std::to_string(goal) : ""), num(u.mhz));
        if (goal)
            for (int x = 8; x < 228; x += 8) c.drawFastHLine(x, 41 + 89 - (int)(goal / top * 89), 4, PWR);
        return;
    }
    if (level == 2) {
        graph(c, 22, 55, unit, 0, 100, color, tr("Load", "Загрузка"), num((int)lroundf(u.load), "%"));
        float peak = tMax[die ? unit + 1 : 0];
        std::string name = !die ? "SoC" : unit == 0 ? tr("CPU", "ЦП") : tr("GPU", "ГП");
        graph(c, 79, 55, !die ? H_TEMP : unit == 0 ? H_TCPU : H_TGPU, 20, die ? 100 : 90, TEMP,
              name + tr(" temp., max ", " темп., макс ") + deg(peak), deg(t));
        return;
    }
    int goal = targetMhz(unit), gov = governor(unit);
    if (!cfg.expert) {
        float part = hi > lo ? (float)(u.mhz - lo) / (hi - lo) : -1;
        gauge(c, 22, tr("Load", "Загрузка"), share(u.load), pct(u.load));
        int over = overStock(unit, u.mhz);  // above the factory clock: say so, a manual clock in amber
        std::string name = over ? tr("Overclock +", "Разгон +") + std::to_string(over) + "%" : u.overrideMhz ? tr("Manual", "Вручную") : tr("Speed", "Скорость");
        gauge(c, 45, name, part, num(u.mhz, tr(" MHz", " МГц")), -999, false, u.overrideMhz ? 0xFFD23F : T1);
        gauge(c, 68, tr("Heat", "Нагрев"), warmth(t), deg(t));
        if (unit == 2)  // how full the memory is
            gauge(c, 91, tr("In use", "Занято"), sh.live.ramTotal > 0 ? (float)sh.live.ramUsed / sh.live.ramTotal : -1,
                  sh.live.ramUsed < 0 ? "—" : dec(sh.live.ramUsed / 1024.0f, tr(" GB", " ГБ")));
        else {
            // Green line: about what a Mariko console takes at Nintendo's own clock (Horizon OC tables, speedo
            // near 1650: CPU 1020 MHz, GPU 460 handheld / 768 dock). The name turns red above the guide's limit.
            int stock = sh.soc != "mariko" ? 0 : unit == 0 ? 640 : sh.live.mode == "docked" ? 645 : 610;
            gauge(c, 91, tr("Voltage", "Напряжение"), u.mv < 0 ? -1 : (u.mv - 500) / 700.0f, num(u.mv, tr(" mV", " мВ")),
                  -999, false, u.mv > (unit == 0 ? 1120 : 825) ? 0xFF9A9A : T1, stock ? (stock - 500) / 700.0f : -1);
        }
        // the bottom strip: what the governor does (or what to press) on the left, the clock on the right
        bool waiting = pending[unit];
        std::string note = !sh.paired ? tr("not paired: S", "нет пары: S") : waiting ? tr("Enter yes · W save", "Enter да · W сохранить")
                         : gov == 1 ? tr("governor ON · G", "говернор ВКЛ · G") : gov == 0 && unit < 2 ? tr("governor off · G", "говернор выкл · G")
                         : tr("target", "цель");
        uint32_t ink = !sh.paired ? PWR : waiting ? OK : gov == 1 ? PWR : T2;
        int shown = waiting ? pending[unit] : goal ? goal : u.mhz;
        c.fillRoundRect(3, 113, 228, 21, 4, waiting ? SEL : PANEL);
        text(c, fS, 9, 129, note, ink, textdatum_t::baseline_left);
        // while a change waits, the note needs the room of the two signs
        text(c, fB, 225, 129, waiting ? std::to_string(shown) : "−  " + std::to_string(shown) + "  +", T1, textdatum_t::baseline_right);
    } else {
    c.fillRoundRect(3, 22, 126, 64, 4, PANEL);
    c.fillRect(3, 26, 3, 56, color);
    text(c, fS, 11, 24, tr("now, MHz", "сейчас, МГц"), T2);
    text(c, fXL, 11, 84, num(u.mhz), T1, textdatum_t::bottom_left);
    text(c, fB, 125, 23, deg(t), heat(t, die), textdatum_t::top_right);
    c.fillRoundRect(132, 22, 101, 64, 4, PANEL);
    text(c, fS, 139, 24, u.overrideMhz ? tr("manual", "вручную") : tr("target", "цель"), u.overrideMhz ? PWR : T2);
    text(c, fT, 139, 39, goal ? std::to_string(goal) : "—", T1);
    std::string extra = unit == 2 ? (sh.live.ramUsed < 0 ? "" : dec(sh.live.ramUsed / 1024.0f, "G")) : num(u.mv, "mV");
    text(c, fS, 139, 67, num((int)lroundf(u.load), "%") + " · " + extra, T2);
    }
    if (!cfg.expert) return;
    int base = goal ? goal : u.mhz;
    c.fillRoundRect(3, 89, 230, 44, 4, pending[unit] ? SEL : PANEL);
    text(c, fT, 120, 90, "−   " + std::to_string(pending[unit] ? pending[unit] : base) + "   +", pending[unit] ? T1 : T3, textdatum_t::top_center);
    std::string hint = tr("keys − +  change target", "клавиши − +  цель");
    uint32_t hc = T3;
    if (!sh.paired) { hint = tr("view only: not paired (S)", "только просмотр: нет пары (S)"); hc = PWR; }
    else if (pending[unit]) { hint = tr("Enter apply · W profile", "Enter да · W в профиль"); hc = OK; }
    else if (gov == 1) { hint = tr("governor ON · G turn off", "говернор ВКЛ · G выкл"); hc = PWR; }
    else if (gov == 0 && unit < 2) hint = tr("governor off · G turn on", "говернор выкл · G вкл");
    else if (unit == 2) hint = tr("keys − +  ·  no RAM governor", "− + цель · у ОЗУ нет говернора");
    text(c, fS, 120, 115, hint, hc, textdatum_t::top_center);
}

void footer(M5Canvas& c, const std::string& s);

void uvPage(M5Canvas& c) {
    const Uv& u = sh.uv;
    if (sh.conn != Conn::Online || !u.known) { text(c, fT, 120, 56, tr("Waiting for the Switch…", "Жду консоль…"), T2, textdatum_t::top_center); return; }
    if (u.old) { wrap(c, fM, 8, 44, 224, tr("Undervolt needs swmon 0.6.0 on the Switch.", "Для андервольта нужен swmon 0.6.0 на Switch."), T1, true); return; }
    if (page == PMEM && u.ram.empty() && u.trial.empty() && u.reason.empty()) { wrap(c, fM, 8, 44, 224, tr("Memory tuning needs swmon 0.7.0 and a Switch with Mariko.", "Для настройки памяти нужны swmon 0.7.0 и Switch на Mariko."), T1, true); return; }
    if (!u.trial.empty()) {
        bool running = u.trial == "running";
        text(c, fT, 120, 22, running ? tr("Trial is running", "Идёт проба") : tr("Trial written", "Проба записана"), running ? PWR : T1, textdatum_t::top_center);
        int y = 45;
        for (size_t i = 0; i < u.changes.size() && i < 3; i++, y += 17) {
            text(c, fM, 8, y, uvName(u.changes[i].key), T2);
            text(c, fM, 232, y, uvValue(u.changes[i].key, u.changes[i].from) + " → " + uvValue(u.changes[i].key, u.changes[i].to), T1, textdatum_t::top_right);
        }
        if (u.changes.size() > 3) text(c, fS, 232, y - 2, "+" + std::to_string(u.changes.size() - 3), T3, textdatum_t::top_right);
        text(c, fS, 120, 101, running ? tr("Froze? Just restart", "Зависло? Просто перезагрузи")
                                      : tr("Takes effect after a restart", "Заработает после перезагрузки"), T2, textdatum_t::top_center);
        footer(c, running ? tr("K keep    X drop", "K оставить    X отмена") : tr("Enter restart    X cancel", "Enter перезагрузить    X отмена"));
        return;
    }
    if (!u.reason.empty()) {
        std::string why = u.reason == "need_autostart" ? tr("First turn on the start of swmon with the Switch: it is what brings the old voltages back. Press Enter.",
                                                            "Сначала включи запуск swmon вместе с консолью: он и возвращает старые вольты. Нажми Enter.")
                          : u.reason == "kip_not_loaded" ? tr("The Switch was started without the Horizon OC kip. Start it the usual way.",
                                                              "Консоль загружена без kip Horizon OC. Загрузи её как обычно.")
                          : u.reason == "kip_mismatch" ? tr("Horizon OC settings and kip differ. Press Save KIP Settings in Horizon OC and restart.",
                                                            "Настройки Horizon OC расходятся с kip. Нажми там Save KIP Settings и перезагрузи.")
                          : u.reason == "unknown_version" ? tr("This Horizon OC version is unknown, so nothing is changed.", "Эта версия Horizon OC неизвестна, поэтому ничего не меняется.")
                          : tr("No supported Horizon OC on this console.", "На этой консоли нет подходящего Horizon OC.");
        wrap(c, fM, 8, 30, 224, why, T1, true);
        return;
    }
    std::vector<int> loads = uvLoads();
    const int rows = 6, np = (int)uvList().size(), n = np + (int)loads.size();
    int top = std::max(0, std::min(cursor - rows / 2, n - rows));
    for (int i = top; i < n && i < top + rows; i++) {
        int y = 21 + (i - top) * 16;
        bool sel = i == cursor;
        if (i >= np) {
            if (sel) c.fillRoundRect(2, y, 232, 16, 3, SEL);
            text(c, fS, 8, y + 1, loads[i - np] == 0   ? tr("Load Horizon OC defaults", "Загрузить заводские")
                                  : loads[i - np] == 1 ? tr("Load as it was before", "Загрузить как было")
                                                       : tr("Load usual chip timings", "Тайминги моего чипа"), sel ? T1 : T2);
            continue;
        }
        const UvParam& p = uvList()[i];
        int v = uvShown(p);
        uint32_t mark = v == p.value ? T1 : uvRiskier(p, v) ? PWR : OK;
        if (sel) { c.fillRoundRect(2, y, 232, 16, 3, SEL); c.fillRect(2, y, 3, 16, page == PMEM ? RAM : p.key.rfind("gpu", 0) == 0 ? GPU : CPU); }
        text(c, fS, 8, y + 1, cut(c, fS, uvName(p.key), 108), sel ? T1 : T2);
        int lo = std::min(p.lo, p.value), hi = std::max(p.hi, p.value);
        auto at = [&](int x) { return 120 + (hi > lo ? (int)((long long)(x - lo) * 52 / (hi - lo)) : 0); };
        c.fillRoundRect(118, y + 6, 58, 4, 2, GRID);
        c.drawFastVLine(at(p.value) , y + 3, 10, T3);
        c.fillSmoothCircle(at(v), y + 8, sel ? 5 : 3, mark);
        text(c, fS, 232, y + 1, uvValue(p.key, v), mark, textdatum_t::top_right);
    }
    if (n > rows) dots(c, 2, top > 0);
    std::string hint = tr("view only: not paired (S)", "только просмотр: нет пары (S)");
    if (sh.paired) {
        if (cursor >= np) hint = tr("Enter: move the sliders", "Enter: переставить ползунки");
        else if (!uvChanges().empty()) hint = tr("Enter try    X reset", "Enter пробовать    X сброс");
        else if (page == PMEM) hint = uvList()[cursor].key[0] == 't' ? tr("− +   bigger = tighter", "− +   больше = туже") : tr("− +   change", "− +   изменить");
        else hint = uvList()[cursor].risk > 0 ? tr("− +   bigger = fewer volts", "− +   больше = меньше вольт")
                                              : tr("− +   smaller = fewer volts", "− +   меньше = меньше вольт");
    }
    footer(c, hint);
}

void pages(M5Canvas& c) {
    const Live& v = sh.live;
    if (sh.conn != Conn::Online && page != PSET) {
        const char* a = !P->wifiUp() ? tr("Waiting for Wi-Fi…", "Жду Wi-Fi…") : tr("Looking for Switch…", "Ищу Switch…");
        text(c, fT, 120, 30, a, T1, textdatum_t::top_center);
        std::string net = cfg.apMode ? tr("Connect the Switch to ", "Подключи Switch к сети ") + P->apName() : tr("Network: ", "Сеть: ") + (cfg.ssid.empty() ? tr("not set", "не выбрана") : cfg.ssid);
        int y = wrap(c, fM, 6, 58, 228, net, T2, true);
        wrap(c, fS, 6, y + 4, 228, (cfg.lastIp.empty() ? tr("Start swmon on the Switch. S: settings", "Запусти swmon на Switch. S — настройки")
                                             : tr("Asleep? Press a button on it. S: settings", "Спит? Разбуди приставку. S — настройки")), T3, true);
        return;
    }
    scrollDots(c);
    switch (page) {
        case OVER:
            if (level == 0 && !cfg.expert) {
                gauge(c, 22, tr("CPU", "Процессор"), share(v.cpu.load), pct(v.cpu.load), v.tCpu, true);
                gauge(c, 45, tr("Graphics", "Графика"), share(v.gpu.load), pct(v.gpu.load), v.tGpu, true);
                gauge(c, 68, tr("Memory", "Память"), share(v.ram.load), pct(v.ram.load));
                gauge(c, 91, tr("Chip heat", "Нагрев"), warmth(v.tSoc), deg(v.tSoc));
                gauge(c, 113, tr("Fan", "Вентилятор"), share(v.fan), pct(v.fan));
            } else if (level == 0) {
                const Unit* units[3] = {&v.cpu, &v.gpu, &v.ram};
                const char* plain[3] = {tr("CPU MHz", "ЦП МГц"), tr("GPU MHz", "ГП МГц"), tr("RAM MHz", "ОЗУ МГц")};
                const char* hand[3] = {tr("CPU set", "ЦП ручн."), tr("GPU set", "ГП ручн."), tr("RAM set", "ОЗУ ручн.")};
                for (int i = 0; i < 3; i++) {
                    bool manual = units[i]->overrideMhz;
                    tileAt(c, i, kUnitColor[i], manual ? hand[i] : plain[i], num(units[i]->mhz), T1, manual ? PWR : T2);
                }
                for (int i = 0; i < 2; i++) {  // CPU and GPU temperature in the corner of their cards
                    float t = i ? v.tGpu : v.tCpu;
                    if (t > -100) text(c, fS, 3 + i * 116 + 111, TOP + 5, deg(t), heat(t, true), textdatum_t::top_right);
                }
                tileAt(c, 3, TEMP, "SoC", deg(v.tSoc), heat(v.tSoc));
            } else if (level == 1) {
                tileAt(c, 0, FAN, tr("Fan", "Вентилятор"), num(v.fan, "%"));
                tileAt(c, 1, PWR, onBattery() ? tr("Draw, W", "Расход, Вт") : tr("To battery, W", "В батарею, Вт"), v.hasPower ? (onBattery() ? dec(fabsf(v.powerW)) : dec(v.powerW)) : "—");
                tileAt(c, 2, OK, tr("Battery, %", "Батарея, %"), num((int)lroundf(v.batPct)));  // "100%" would not fit in the big font
                tileAt(c, 3, T2, "FPS", num(v.fps));
            } else if (level == 2) {
                graph(c, 22, 55, H_CPU, 0, 100, CPU, tr("CPU load", "Загрузка ЦП"), num((int)lroundf(v.cpu.load), "%"));
                graph(c, 79, 55, H_GPU, 0, 100, GPU, tr("GPU load", "Загрузка ГП"), num((int)lroundf(v.gpu.load), "%"));
            } else {
                graph(c, 22, 55, H_RAM, 0, 100, RAM, tr("RAM load", "Загрузка ОЗУ"), num((int)lroundf(v.ram.load), "%"));
                graph(c, 79, 55, H_TEMP, 20, 90, TEMP, tr("SoC temperature", "Температура SoC"), deg(v.tSoc));
            }
            return;
        case PCPU: unitPage(c, 0); return;
        case PGPU: unitPage(c, 1); return;
        case PRAM: unitPage(c, 2); return;
        case PSENS:
            if (level == 0 && !cfg.expert) {
                gauge(c, 22, tr("CPU", "Процессор"), warmth(v.tCpu), deg(v.tCpu));
                gauge(c, 45, tr("Graphics", "Графика"), warmth(v.tGpu), deg(v.tGpu));
                gauge(c, 68, tr("Chip", "Чип"), warmth(v.tSoc), deg(v.tSoc));
                gauge(c, 91, tr("Case", "Корпус"), warmth(v.tSkin), deg(v.tSkin));
                text(c, fS, 118, 116, tr("Max: CPU ", "Максимум: ЦП ") + deg(tMax[1]) + tr("  GPU ", "  ГП ") + deg(tMax[2]) + "   R", T2, textdatum_t::top_center);
            } else if (level == 0) {
                auto peak = [](float now, float max) { return deg(now) + tr("   max ", "   макс ") + deg(max); };
                facts(c, 22, {{"SoC", peak(v.tSoc, tMax[0])}, {tr("CPU", "ЦП"), peak(v.tCpu, tMax[1])}, {tr("GPU", "ГП"), peak(v.tGpu, tMax[2])},
                              {tr("Board / skin", "Плата / корпус"), deg(v.tPcb) + " / " + deg(v.tSkin)},
                              {tr("Battery", "Батарея"), deg(v.tBat)}, {tr("Fan", "Вентилятор"), num(v.fan, "%")}});
            } else if (level == 1) {
                facts(c, 22, {{onBattery() ? tr("Console draw", "Расход консоли") : tr("Into battery", "В батарею"), flow(v.powerW)},
                              {tr("Average", "Среднее"), flow(v.powerAvgW)}, {tr("Battery", "Батарея"), num((int)lroundf(v.batPct), "%")},
                              {tr("Voltage", "Напряжение"), num(v.batMv, tr(" mV", " мВ"))}});
                text(c, fS, 120, 119, onBattery() ? tr("all the console takes", "всё, что берёт консоль") : tr("charging: draw not measured", "на зарядке расход не виден"), T3, textdatum_t::top_center);
            } else {
                graph(c, 22, 55, H_TEMP, 20, 90, TEMP, tr("SoC temperature", "Температура SoC"), deg(v.tSoc));
                graph(c, 79, 55, H_POWER, 0, 20, PWR, onBattery() ? tr("Draw, 0–20 W", "Расход, 0–20 Вт") : tr("Battery flow", "Ток батареи"), flow(v.powerW));
            }
            return;
        case PPROFILE: {
            // whose profile: the game's name on its own line, the columns under it
            marquee(c, 0, fS, 8, 20, 224, 17, 33, v.tid.empty() ? std::string(tr("global", "общий")) : gameName(v.tid), T1);
            text(c, fS, 135, 38, tr("CPU", "ЦП"), CPU, textdatum_t::top_right);
            text(c, fS, 184, 38, tr("GPU", "ГП"), GPU, textdatum_t::top_right);
            text(c, fS, 232, 38, tr("RAM", "ОЗУ"), RAM, textdatum_t::top_right);
            const char* names[4] = {tr("Handheld", "Портатив"), "USB", tr("Charger", "Зарядка"), tr("Dock", "Док")};
            for (int m = 0; m < 4; m++) {
                int y = 56 + m * 19;
                bool cur = v.mode == kModes[m];
                if (cur) c.fillRoundRect(3, y - 1, 234, 19, 4, SEL);
                text(c, fM, 8, y, names[m], cur ? T1 : T2);
                for (int k = 0; k < 3; k++)
                    text(c, fM, 135 + k * 49 - (k == 2 ? 1 : 0), y, sh.profileOk && sh.profile[m][k] ? std::to_string(sh.profile[m][k]) : "·", cur ? T1 : T2, textdatum_t::top_right);
            }
            return;
        }
        case PCHEATS: {
            if (!v.tid.empty()) {
                std::string game = gameName(v.tid);
                Font& f = width(c, fB, game) <= 228 ? fB : fS;
                marquee(c, 0, f, 6, 19, 228, 19, 34, game, T1);
            }
            if (v.tid.empty()) wrap(c, fM, 6, 58, 228, tr("Start a game on the Switch", "Запусти игру на Switch"), T2, true);
            else if (!sh.cheatsOk) wrap(c, fM, 6, 58, 228, tr("Reading cheats…", "Читаю читы…"), T2, true);
            else if (sh.cheats.empty())
                wrap(c, fM, 6, 46, 228, sh.hasCheatBuild ? tr("No cheats for this game.", "Для этой игры читов нет.") : tr("No cheat file for this game version on the SD card.", "На SD нет файла читов для этой версии игры."), T2, true);
            else {
                std::vector<std::pair<std::string, std::string>> items;
                for (auto& ch : sh.cheats) items.push_back({ch.name, ch.master ? "master" : ch.on ? tr("ON", "ВКЛ") : "—"});
                cursor = std::min(cursor, (int)items.size() - 1);
                list(c, 39, 5, items);
            }
            return;
        }
        case PPADS: {
            if (!v.extras) { wrap(c, fM, 6, 46, 228, tr("Update swmon on the Switch (0.4.0)", "Обнови swmon на Switch (0.4.0)"), T2, true); return; }
            if (v.pads.empty()) { wrap(c, fM, 6, 58, 228, tr("No controllers", "Нет геймпадов"), T2, true); return; }
            std::vector<std::pair<std::string, std::string>> items;
            for (auto& p : v.pads) {
                std::string name = p.player == 0 ? tr("Console", "Консоль") : std::to_string(p.player) + ". " +
                    (p.type == "pro" ? "Pro" : p.type == "joycons" ? "Joy-Con" : p.type == "joy_left" ? "Joy-Con L" : p.type == "joy_right" ? "Joy-Con R" : tr("Pad", "Пад"));
                std::string link = p.conn == "bluetooth" ? "BT" : p.conn == "usb" ? "USB" : p.conn == "rail" ? "" : "?";
                std::string bat = p.battery < 0 ? "—" : std::to_string(p.battery * 25) + "%";
                items.push_back({name + (link.empty() ? "" : " · " + link), bat + (p.charging ? " +" : "")});
            }
            cursor = std::min(cursor, (int)items.size() - 1);
            list(c, 23, 5, items);
            text(c, fS, 120, 120, tr("+ charging · approximate", "+ заряжается · примерно"), T3, textdatum_t::top_center);
            return;
        }
        case PSYS: {
            if (!v.extras) { wrap(c, fM, 6, 46, 228, tr("Update swmon on the Switch (0.4.0)", "Обнови swmon на Switch (0.4.0)"), T2, true); return; }
            if (level == 0) {
                row(c, 23, "FPS", num(v.fps), FAN);
                row(c, 61, tr("Render height", "Высота рендера"), v.renderHeight < 0 ? "—" : std::to_string(v.renderHeight) + "p", GPU);
                row(c, 99, tr("Screen rate", "Герцовка"), v.refreshHz < 0 ? "—" : std::to_string(v.refreshHz) + tr(" Hz", " Гц"), RAM);
                return;
            }
            if (level == 1) {
                int u = v.usb30Saved >= 0 ? v.usb30Saved : v.usb30;
                bool wait = v.usb30 >= 0 && v.usb30Saved >= 0 && v.usb30 != v.usb30Saved;
                row(c, 22, wait ? tr("USB after reboot", "USB после рестарта") : tr("USB mode", "Режим USB"), u < 0 ? "—" : u ? "3.0" : "2.0", wait ? PWR : CPU, 30, cursor == SYS_USB);
                button(c, 55, 30, tr("Restart the Switch", "Перезагрузить консоль"), PWR, cursor == SYS_REBOOT);
                button(c, 88, 30, tr("Turn the Switch off", "Выключить консоль"), BAD, cursor == SYS_OFF);
            } else {
                row(c, 22, tr("Start with Switch", "Старт с консолью"), v.autostart < 0 ? "—" : v.autostart ? tr("yes", "да") : tr("no", "нет"), v.autostart == 1 ? OK : PWR, 30, true);
                const char* ch = v.charger == "enough" ? tr("enough", "хватает") : v.charger == "low" ? tr("too weak", "слабая") : v.charger == "unsupported" ? tr("wrong", "не та") : v.charger == "none" ? tr("none", "нет") : "—";
                row(c, 55, tr("Charger", "Зарядка"), ch, v.charger == "low" || v.charger == "unsupported" ? BAD : PWR, 30);
                std::string net = v.net == "ethernet" ? tr("cable", "кабель") : v.net == "wifi" ? "Wi-Fi " + (v.wifiBars < 0 ? std::string() : std::to_string(v.wifiBars) + "/3") : "—";
                row(c, 88, tr("Network", "Сеть"), net, CPU, 30);
            }
            text(c, fS, 118, 120, level == 1 ? tr(";  .  choose    Enter press", ";  .  выбрать   Enter нажать") : tr("so the remote works at once", "чтобы пульт работал сразу"), T2, textdatum_t::top_center);
            return;
        }
        case PUV: case PMEM: uvPage(c); return;
        case PSET: {
            std::vector<std::pair<std::string, std::string>> items = {
                {tr("Language", "Язык"), tr("English", "Русский")},
                {tr("Mode (V)", "Режим (V)"), cfg.expert ? tr("expert", "экспертный") : tr("simple", "простой")},
                {tr("Connect via", "Связь"), cfg.apMode ? tr("direct", "напрямую") : tr("router", "роутер")},
                {tr("Network", "Сеть"), cfg.apMode ? P->apName() : cfg.ssid},
                {tr("Own Wi-Fi key", "Свой пароль"), cfg.apPass},
                {tr("Switch IP", "Адрес консоли"), cfg.manualIp.empty() ? (sh.conn == Conn::Online ? sh.ip : tr("auto", "авто")) : cfg.manualIp},
                {tr("Control", "Управление"), sh.paired ? tr("allowed", "разрешено") : tr("view only", "только смотреть")},
                {tr("Skip lock screen", "Без блокировки"), sh.live.unlock < 0 ? "—" : sh.live.unlock ? tr("yes", "да") : tr("no", "нет")},
                {tr("Brightness", "Яркость"), std::to_string((cfg.brightness + 1) * 25) + "%"},
                {tr("Back up settings", "Копия настроек"), tr("to SD", "на SD")},
                {tr("About", "О программе"), APP_VERSION}};
            list(c, 21, 6, items);
            return;
        }
    }
}

// ---------------------------------------------------------------- full screens
void header(M5Canvas& c, const std::string& s) {
    c.fillRect(0, 0, 240, TOP, BAR);
    text(c, fB, 6, 2, cut(c, fB, s, 228), T1);
}
void footer(M5Canvas& c, const std::string& s) {
    c.fillRect(0, 118, 240, 17, BAR);
    text(c, fS, 120, 119, s, T2, textdatum_t::top_center);
}

void choice(M5Canvas& c, int y, bool sel, const std::string& a, const std::string& b) {
    c.fillRoundRect(6, y, 228, 45, 4, sel ? SEL : PANEL);
    if (sel) c.fillRect(6, y, 3, 45, CPU);
    text(c, fT, 16, y + 3, a, T1);
    text(c, fS, 16, y + 27, b, T2);
}
}  // namespace

bool appTyping() { return screen == TEXT; }

void appBegin(Platform* p, const Settings& s) {
    P = p;
    cfg = s;
    fS.load(font_s, sizeof font_s); fM.load(font_m, sizeof font_m); fB.load(font_b, sizeof font_b);
    fT.load(font_t, sizeof font_t); fXL.load(font_xl, sizeof font_xl);
    P->brightness(cfg.brightness);
    linkToken(cfg.token);
    linkStart();
    linkTarget(cfg.manualIp, cfg.lastIp);
    if (cfg.setupDone) P->applyWifi(cfg);
    else { wizard = true; screen = LANG; cursor = 0; }
}

void appSetWifi(const std::string& ssid, const std::string& pass) {
    cfg.ssid = ssid; cfg.pass = pass; cfg.apMode = false; cfg.lastIp.clear();
    useWifi();
    finishWizard();
}

void appForgetAddress() {
    cfg.manualIp.clear();
    cfg.lastIp.clear();
    store();
    linkTarget("", "");
}

void appButton() {
    cfg.brightness = (cfg.brightness + 1) % 4;
    P->brightness(cfg.brightness);
    store();
}

void appTick() {
    readOwnBattery();
    P->brightness(cfg.brightness);
    linkNetwork(P->wifiUp(), P->localIp());
    sh = linkGet();

    if (sh.conn == Conn::Online && sh.ip != cfg.lastIp) { cfg.lastIp = sh.ip; store(); }
    if (sh.token != cfg.token) { cfg.token = sh.token; store(); }

    if (sh.seq != histSeq) {
        histSeq = sh.seq;
        if (!paused) {
            if (histLen == HIST) {
                for (auto& h : hist) std::copy(h + 1, h + HIST, h);
                histLen--;
            }
            const Live& v = sh.live;
            float row[H_COUNT] = {v.cpu.load, v.gpu.load, v.ram.load, v.tSoc, (float)v.fan, v.hasPower ? fabsf(v.powerW) : -999, v.tCpu, v.tGpu,
                                  (float)v.cpu.mhz, (float)v.gpu.mhz, (float)v.ram.mhz};
            for (int i = 0; i < H_COUNT; i++) hist[i][histLen] = (i < H_TEMP && row[i] < 0) ? -999 : row[i];
            histLen++;
        }
        const float temps[3] = {sh.live.tSoc, sh.live.tCpu, sh.live.tGpu};
        for (int i = 0; i < 3; i++) tMax[i] = std::max(tMax[i], temps[i]);
        // Thermal guard: drop manual clocks at 80 °C (game profiles are not touched).
        const Live& v = sh.live;
        if (v.tSoc >= 80 && sh.paired && (v.cpu.overrideMhz || v.gpu.overrideMhz || v.ram.overrideMhz) && P->ms() - guardAt > 10000) {
            guardAt = P->ms();
            linkOverrideClear("ok:hot");  // the notice comes with the answer, in red
        }
    }

    if (sh.conn == Conn::Online && sh.live.uvTrial != uvSeen) {
        uvSeen = sh.live.uvTrial;
        if (uvSeen == "running" && !isTune(page)) say(tr("A tuning trial is running: U or M", "Идёт проба настроек: U или M"), PWR, 6000);
    }
    std::string n = linkTakeNotice();
    if (!n.empty()) {
        if (n == "ok:applied" && (page == PCPU || page == PGPU) && governor(page - PCPU) == 1) say(tr("Target set. Reached only under load", "Цель задана. Будет под нагрузкой"), PWR);
        else if (n == "ok:applied") say(tr("Applied until reboot", "Применено до перезагрузки"));
        else if (n == "ok:uv_try") askRestart();
        else if (n == "ok:uv_keep") say(tr("Values kept", "Значения оставлены"));
        else if (n == "ok:uv_cancel") { if (uvCancelRunning) askRestart(); else say(tr("Trial cancelled", "Проба отменена")); uvCancelRunning = false; }
        else if (n == "step_too_big") say(tr("Too big a step", "Слишком большой шаг"), BAD);
        else if (n == "need_autostart") say(tr("Turn on swmon autostart first", "Сначала автозапуск swmon"), BAD);
        else if (n == "kip_mismatch" || n == "kip_not_loaded" || n == "no_kip") say(tr("Horizon OC kip is not ready", "kip Horizon OC не готов"), BAD);
        else if (n == "one_at_a_time") say(tr("Finish the other trial first", "Сначала закончи другую пробу"), BAD);
        else if (n == "trial_running") say(tr("A trial is already running", "Проба уже идёт"), BAD);
        else if (n == "ok:gov_on") say(tr("Governor on until reboot", "Говернор включён до перезагрузки"));
        else if (n == "ok:gov_off") say(tr("Governor off until reboot", "Говернор выключен до перезагрузки"));
        else if (n == "ok:reset") say(tr("Manual clocks removed", "Ручные частоты сняты"));
        else if (n == "ok:hot") say(tr("Overheat 80°: manual clocks removed", "Перегрев 80°: ручные частоты сняты"), BAD, 8000);
        else if (n == "ok:saved") say(tr("Saved to the profile", "Записано в профиль"));
        else if (n == "ok:snapshot") say(tr("Snapshot saved on the SD card", "Снимок сохранён на SD"));
        else if (n == "ok:autoon") say(tr("The remote will connect by itself", "Пульт будет подключаться сам"));
        else if (n == "ok:autooff") say(tr("Start swmon by hand from now", "Теперь swmon вручную"));
        else if (n == "ok:unlockon") say(tr("The menu opens by itself", "Меню откроется само"));
        else if (n == "ok:unlockoff") say(tr("The lock screen stays", "Блокировка остаётся"));
        else if (n == "ok:usb30") say(tr("Saved. Restart the Switch", "Нужна перезагрузка"));
        else if (n == "ok:reboot") say(tr("Restarting the Switch…", "Перезагружаю консоль…"));
        else if (n == "ok:off") say(tr("Turning the Switch off…", "Выключаю консоль…"));
        else if (n == "not_found") say(tr("Update swmon on the Switch", "Обнови swmon на Switch"), BAD);
        else if (n == "ok:paired") { say(tr("Paired", "Сопряжено")); if (screen == PAIRING) screen = MAIN; }
        else if (n == "ok:unpaired") say(tr("Pairing removed", "Сопряжение удалено"));
        else if (n == "over_limit") say(tr("Above the safe limit", "Выше безопасного предела"), BAD);
        else if (n == "not_in_freq_list") say(tr("Clock not allowed here", "Эта частота сейчас недоступна"), BAD);
        else if (n == "unauthorized") say(tr("Pair again", "Нужно сопрячь заново"), BAD);
        else if (n == "hoc_unavailable") say(tr("Horizon OC is not running", "Horizon OC не отвечает"), BAD);
        else if (n == "no_answer") say(tr("Not sent. Is the Switch asleep?", "Не дошло. Приставка спит?"), BAD, 6000);
        else if (n == "no_reply") say(tr("No reply. Check if it took", "Нет ответа. Проверь, дошло ли"), BAD, 6000);
        else say(tr("Error: ", "Ошибка: ") + n, BAD);
    }

    if (screen == SCAN && scanning && P->scanResult(nets)) scanning = false;
}

void appKey(Key k) {
    bool esc = k.esc || k.ch == '`';
    char ch = (k.ch >= 'A' && k.ch <= 'Z') ? k.ch + 32 : k.ch;

    if (screen == TEXT) {
        if (esc) screen = MAIN;
        else if (k.enter) { auto done = textDone; std::string v = textValue; screen = MAIN; done(v); }
        else if (k.back) {
            while (!textValue.empty() && (textValue.back() & 0xC0) == 0x80) textValue.pop_back();
            if (!textValue.empty()) textValue.pop_back();
        } else if (k.tab) textSecret = !textSecret;
        else if (k.ch >= 32 && textValue.size() < 63) textValue += k.ch;
        return;
    }
    switch (screen) {
        case LANG:
            if (k.up || k.down) cursor ^= 1;
            if (ch == '1') cursor = 0;
            if (ch == '2') cursor = 1;
            if (k.enter || ch == '1' || ch == '2') { cfg.ru = cursor == 1; store(); screen = MODE; cursor = 0; }
            return;
        case MODE:
            if (k.up || k.down) cursor ^= 1;
            if (ch == '1') cursor = 0;
            if (ch == '2') cursor = 1;
            if (k.enter || ch == '1' || ch == '2') chooseMode(cursor == 1);
            else if (esc) { screen = wizard ? LANG : MAIN; cursor = 0; }
            return;
        case SCAN:
            if (esc) { screen = wizard ? MODE : MAIN; cursor = wizard ? 0 : S_NET; return; }
            if (ch == 'r' && !scanning) startScan();
            if (ch == 'm') {
                openText(tr("Network name", "Имя сети"), "", false, [](const std::string& v) { if (!v.empty()) pickNetwork(WifiNet{v, 0, false}); });
                return;
            }
            if (k.up && cursor > 0) cursor--;
            if (k.down && cursor + 1 < (int)nets.size()) cursor++;
            if (k.enter && cursor < (int)nets.size()) pickNetwork(nets[cursor]);
            return;
        case APINFO:
            if (k.enter || esc) { if (wizard) finishWizard(); else screen = MAIN; }
            return;
        case PAIRING:
            if (esc) screen = MAIN;
            else if (k.enter && sh.pair == Pair::Failed) startPair();
            return;
        case CONFIRM:
            if (k.enter) { auto yes = confirmDone; screen = confirmBack; yes(); }
            else if (esc || k.back) screen = confirmBack;
            return;
        case HELP:
            if (k.up || k.down) cursorHelp = (cursorHelp + (k.down ? 1 : 2)) % 3; else screen = MAIN;
            return;
        case ABOUT:
            screen = MAIN;
            return;
        default: break;
    }

    // main pages
    if (ch == 'h') { screen = HELP; cursorHelp = 0; return; }
    if (ch == 's') { goPage(PSET); return; }
    if (ch >= '1' && ch <= '9') { goPage(ch - '1'); return; }
    if (ch == '0') { goPage(PSET); return; }
    if (k.left || k.right) {
        int dir = k.left ? -1 : 1, next = (page + dir + PAGES) % PAGES;
        while (isTune(next) && !cfg.expert) next += dir;
        goPage(next);
        return;
    }
    if (ch == 'u' || ch == 'm') {
        if (cfg.expert) goPage(ch == 'u' ? PUV : PMEM); else say(tr("Tuning: expert mode only (V)", "Тюнинг: только экспертный (V)"), PWR);
        return;
    }
    if (esc || (k.back && page != PCPU && page != PGPU && page != PRAM)) {
        if (level) level = cursor = 0; else goPage(OVER);
        return;
    }
    if (ch == 'v') { cfg.expert = !cfg.expert; store(); if (!cfg.expert && isTune(page)) goPage(OVER); say(cfg.expert ? tr("Expert mode", "Экспертный режим") : tr("Simple mode", "Простой режим")); return; }
    if (ch == 'r' && (page == PSENS || (page >= PCPU && page <= PRAM))) { tMax[0] = tMax[1] = tMax[2] = -999; say(tr("Maximum reset", "Максимум сброшен")); return; }
    if (ch == 'p') { paused = !paused; say(paused ? tr("Graphs paused", "Графики на паузе") : tr("Graphs running", "Графики идут")); return; }
    if (ch == '[' && window > 0) window--;
    if (ch == ']' && window < 2) window++;
    if (ch == '[' || ch == ']') { say(window == 0 ? tr("1 minute", "1 минута") : window == 1 ? tr("2 minutes", "2 минуты") : tr("5 minutes", "5 минут")); return; }

    if (isTune(page)) { uvKey(k, ch); return; }
    if (page == PSET) {
        if (k.up && cursor > 0) cursor--;
        if (k.down && cursor + 1 < S_COUNT) cursor++;
        if (k.enter) openSetting(cursor);
        return;
    }
    if (page == PPADS) {
        if (k.up && cursor > 0) cursor--;
        if (k.down && cursor + 1 < (int)sh.live.pads.size()) cursor++;
        return;
    }
    if (page == PSYS) {
        if (sh.conn != Conn::Online || !sh.live.extras) return;
        if (k.up && cursor > 0) cursor--;
        if (k.down && cursor + 1 < SYS_COUNT) cursor++;
        level = sysView(cursor);
        if (k.enter) sysPress(cursor);
        return;
    }
    if (page == PCHEATS) {
        if (k.up && cursor > 0) cursor--;
        if (k.down && cursor + 1 < (int)sh.cheats.size()) cursor++;
        if (k.enter && cursor < (int)sh.cheats.size() && !sh.cheats[cursor].master && canChange())
            linkSetCheat(sh.cheats[cursor].id, !sh.cheats[cursor].on);
        return;
    }
    if (k.down) { if (level < levels(page)) level++; return; }
    if (k.up) { if (level) level--; return; }
    if (ch == 'x' && (page == PPROFILE || page == OVER)) {
        if (canChange()) {
            linkOverrideClear();
            if (governor(0) >= 0) { linkGovernorReset(); govByHand[0] = govByHand[1] = false; }  // back to the profiles
        }
        return;
    }

    if (page >= PCPU && page <= PRAM && !level && sh.conn == Conn::Online) {
        int u = page - PCPU;
        if (ch == '-' || ch == '_') stepTarget(u, -1);
        if (ch == '=' || ch == '+') stepTarget(u, +1);
        if (k.back) pending[u] = 0;
        if (k.enter && pending[u] && canChange()) { linkOverride(u, pending[u]); pending[u] = 0; }
        if (ch == 'x' && canChange()) {
            linkOverride(u, 0);
            if (governor(u) >= 0 && u < 2) {
                linkGovernorReset();  // resets both, so put the other one back if it was switched by hand
                govByHand[u] = false;
                if (govByHand[1 - u] && governor(1 - u) >= 0) linkGovernorKeep(1 - u, governor(1 - u) == 1);
            }
            pending[u] = 0;
        }
        if (ch == 'g' && u < 2) {
            if (governor(u) < 0) say(tr("Update swmon on the Switch (0.3.0)", "Обнови swmon на Switch (0.3.0)"), BAD);
            else if (canChange()) { linkGovernor(u, governor(u) != 1); govByHand[u] = true; }
        }
        if (ch == 'w') {
            int mhz = pending[u] ? pending[u] : targetMhz(u);
            if (mhz && canChange()) {
                std::string what = std::string(pageName(page)) + " " + std::to_string(mhz) + (cfg.ru ? " МГц" : " MHz");
                std::string where = std::string(modeName(sh.live.mode)) + ", " + (sh.live.tid.empty() ? tr("global profile", "общий профиль") : tr("this game", "эта игра"));
                std::string tid = sh.live.tid, mode = sh.live.mode;  // the console may be docked or change games before Enter
                ask(what + tr(" → profile: ", " → в профиль: ") + where + "?", [u, mhz, tid, mode] { linkSaveProfile(u, mhz, tid, mode); pending[u] = 0; });
            }
        }
    }
}

void appDraw(M5Canvas& c) {
    c.fillScreen(BG);
    switch (screen) {
        case MAIN:
            topBar(c);
            pages(c);
            break;
        case LANG:
            header(c, APP_NAME);
            choice(c, 23, cursor == 0, "1  English", "default");
            choice(c, 71, cursor == 1, "2  Русский", "язык интерфейса");
            footer(c, "1 / 2   ↑↓   Enter");
            break;
        case MODE:
            header(c, tr("How to connect?", "Как соединить?"));
            choice(c, 23, cursor == 0, tr("1  Home Wi-Fi", "1  Wi-Fi роутер"), tr("both on the router", "оба в сети роутера"));
            choice(c, 71, cursor == 1, "2  Cardputer", tr("Switch joins Cardputer", "Switch → к Cardputer"));
            footer(c, tr("Enter next   Esc back", "Enter далее   Esc назад"));
            break;
        case SCAN: {
            header(c, tr("Wi-Fi 2.4 GHz", "Wi-Fi 2,4 ГГц"));
            if (scanning) text(c, fT, 120, 56, tr("Scanning…", "Ищу сети…"), T1, textdatum_t::top_center);
            else if (nets.empty()) wrap(c, fM, 6, 50, 228, tr("Nothing found. R to retry", "Ничего нет. R — повторить"), T2, true);
            else {
                std::vector<std::pair<std::string, std::string>> items;
                for (auto& n : nets) items.push_back({n.ssid, std::to_string(n.rssi)});
                list(c, 21, 5, items);
            }
            footer(c, tr("Enter  R rescan  M by name", "Enter  R заново  M вручную"));
            break;
        }
        case TEXT: {
            header(c, textTitle);
            c.fillRoundRect(6, 38, 228, 32, 4, PANEL);
            std::string shown = textSecret ? std::string() : textValue;
            if (textSecret) for (char ch : textValue) if ((ch & 0xC0) != 0x80) shown += "•";
            while (width(c, fT, shown) > 212 && !shown.empty()) {
                size_t n = 1;
                while (n < shown.size() && (shown[n] & 0xC0) == 0x80) n++;
                shown.erase(0, n);
            }
            text(c, fT, 12, 42, shown + "_", T1);
            text(c, fS, 120, 82, tr("Tab show / hide", "Tab — показать / скрыть"), T3, textdatum_t::top_center);
            footer(c, tr("Enter OK    ` cancel", "Enter ОК    ` отмена"));
            break;
        }
        case APINFO: {
            header(c, tr("Connect the Switch", "Подключи Switch"));
            text(c, fS, 6, 24, tr("Switch: Settings › Internet", "Switch: Настройки › Интернет"), T2);
            c.fillRoundRect(3, 44, 234, 46, 4, PANEL);
            text(c, fS, 10, 48, tr("Net", "Сеть"), T2);
            text(c, fB, 232, 47, P->apName(), T1, textdatum_t::top_right);
            text(c, fS, 10, 69, tr("Password", "Пароль"), T2);
            text(c, fB, 232, 68, cfg.apPass, T1, textdatum_t::top_right);
            int n = P->apClients();
            text(c, fM, 120, 96, n ? tr("Device connected ✓", "Подключено ✓") : tr("Waiting…", "Жду подключения…"), n ? OK : T2, textdatum_t::top_center);
            footer(c, tr("Enter done", "Enter готово"));
            break;
        }
        case PAIRING: {
            header(c, tr("Pairing", "Сопряжение"));
            if (sh.pair == Pair::Failed) {
                text(c, fT, 120, 50, tr("Not confirmed", "Не подтверждено"), BAD, textdatum_t::top_center);
                footer(c, tr("Enter retry   Esc back", "Enter ещё раз   Esc назад"));
            } else {
                text(c, fM, 120, 21, tr("On the Switch hold", "На Switch зажми"), T2, textdatum_t::top_center);
                text(c, fXL, 120, 70, "ZL + ZR", T1, textdatum_t::bottom_center);
                text(c, fT, 120, 72, tr("then press −", "и нажми −"), T1, textdatum_t::top_center);
                text(c, fS, 120, 100, "DualSense: L2+R2, Create", T2, textdatum_t::top_center);
                footer(c, tr("Waiting…   Esc back", "Жду…   Esc назад"));
            }
            break;
        }
        case CONFIRM:
            header(c, tr("Confirm", "Подтверждение"));
            wrap(c, fM, 6, 34, 228, confirmText, T1, true);
            footer(c, tr("Enter yes    Esc no", "Enter да    Esc нет"));
            break;
        case HELP: {
            header(c, std::string(tr("Keys", "Клавиши")) + "  " + std::to_string(cursorHelp + 1) + "/3");
            const char* rows[][2] = {{", /", tr("pages", "карточки")}, {"; .", tr("up / down", "вверх / вниз")},
                {"1-9 0", tr("jump to page", "сразу к карточке")}, {"- +", tr("clock, then Enter", "частота, затем Enter")},
                {"W / G", tr("to profile / governor", "в профиль / говернор")}, {"X", tr("remove manual", "снять ручные")}, {"[ ] P", tr("graph time / pause", "графики: время/пауза")},
                {"S  `", tr("settings / back", "настройки / назад")}, {"V / R", tr("mode / reset max", "режим / сброс макс")}, {"G0", tr("brightness", "яркость")},
                {"U / M", tr("undervolt / memory", "андервольт / память")}};
            dots(c, 3, cursorHelp);
            for (int i = 0; i < 5 && i + cursorHelp * 5 < (int)(sizeof rows / sizeof *rows); i++) {
                text(c, fB, 6, 22 + i * 19, rows[i + cursorHelp * 5][0], T1);
                text(c, fM, 56, 22 + i * 19, rows[i + cursorHelp * 5][1], T2);
            }
            footer(c, tr("↑↓ more   other key: back", "↑↓ ещё   иная клавиша — назад"));
            break;
        }
        case ABOUT: {
            header(c, APP_NAME " " APP_VERSION);
            std::string s = "swmon " + (sh.swmon.empty() ? "—" : sh.swmon) + " · " + sh.model + "\nFW " + sh.fw + " · AMS " + sh.ams + "\nHorizon OC " + sh.hoc + "\nIP " + sh.ip +
                            "\ngithub: chemobook/NXCockpit";
            wrap(c, fS, 6, 26, 228, s, T2);
            footer(c, tr("any key: back", "любая клавиша — назад"));
            break;
        }
    }
    if (toastUntil && (int32_t)(toastUntil - P->ms()) > 0) {
        c.setFont(&fM.f);
        bool two = width(c, fM, toast) > 228;
        int h = two ? 38 : 21, y = 134 - h;  // at the bottom, clear of the big numbers
        c.fillRoundRect(3, y, 234, h, 5, toastColor);
        wrap(c, fM, 6, y + 3, 228, toast, 0x000000, true);
    }
}
