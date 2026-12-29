#include "app.h"
#include "config.h"
#include "fonts.h"
#include "link.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace {
// ---------------------------------------------------------------- look
constexpr uint32_t BG = 0x0D1117, PANEL = 0x181E28, BAR = 0x1E2634, SEL = 0x26344F, GRID = 0x28303E,
                   T1 = 0xECEFF3, T2 = 0x969EAA, T3 = 0x5F6876, CPU = 0x338CED, GPU = 0x9887EF, RAM = 0x00A888,
                   TEMP = 0xE76624, FAN = 0xE24D8B, PWR = 0xD28E05, OK = 0x0AAC23, BAD = 0xEB6263;
const uint32_t kUnitColor[3] = {CPU, GPU, RAM};

struct Font { lgfx::PointerWrapper data; lgfx::VLWfont f; void load(const uint8_t* p, size_t n) { data.set(p, n); f.loadFont(&data); } };
Font fS, fM, fB, fT, fXL;

enum Page { OVER, PCPU, PGPU, PRAM, PTEMP, PPOWER, PPROFILE, PCHEATS, PSET, PAGES };
enum Screen { MAIN, LANG, MODE, SCAN, TEXT, APINFO, PAIRING, CONFIRM, HELP, ABOUT };
enum Setting { S_LANG, S_MODE, S_NET, S_APPASS, S_IP, S_PAIR, S_BRIGHT, S_SNAP, S_ABOUT, S_COUNT };

Platform* P;
Settings cfg;
Shared sh;
Screen screen = MAIN, confirmBack = MAIN;
int page = OVER, level = 0, cursor = 0, window = 0, pending[3] = {0, 0, 0};
bool paused = false, wizard = false;
std::string textTitle, textValue, confirmText, toast;
bool textSecret = false;
std::function<void(const std::string&)> textDone;
std::function<void()> confirmDone;
uint32_t toastUntil = 0, toastColor = OK, guardAt = 0;
std::vector<WifiNet> nets;
bool scanning = false;

constexpr int HIST = 300;
enum Series { H_CPU, H_GPU, H_RAM, H_TEMP, H_FAN, H_POWER, H_COUNT };
float hist[H_COUNT][HIST];
int histLen = 0;
uint32_t histSeq = 0;

const char* tr(const char* en, const char* ru) { return cfg.ru ? ru : en; }
void say(const std::string& s, uint32_t color = OK) { toast = s; toastColor = color; toastUntil = P->ms() + 3000; }
void store() { P->save(cfg); }

const char* pageName(int p) {
    switch (p) {
        case OVER: return tr("Overview", "Обзор");
        case PCPU: return tr("CPU", "ЦП");
        case PGPU: return tr("GPU", "ГП");
        case PRAM: return tr("RAM", "ОЗУ");
        case PTEMP: return tr("Temp / Fan", "Темп / Вент");
        case PPOWER: return tr("Power", "Питание");
        case PPROFILE: return tr("Profile", "Профиль");
        case PCHEATS: return tr("Cheats", "Читы");
        default: return tr("Settings", "Настройки");
    }
}
const char* modeName(const std::string& m) {
    if (m == "docked") return tr("Dock", "Док");
    if (m == "handheld") return tr("Handheld", "Портатив");
    if (m == "charging_usb") return tr("USB charge", "Заряд USB");
    return tr("Charger", "Зарядка");
}

// ---------------------------------------------------------------- actions
void goPage(int p) {
    page = (p + PAGES) % PAGES;
    level = 0; cursor = 0;
    pending[0] = pending[1] = pending[2] = 0;
    linkWatchCheats(page == PCHEATS);
}

void ask(const std::string& text, std::function<void()> yes) {
    confirmText = text;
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
    if (!sh.paired) { ask(tr("Pair with the Switch first?", "Сначала сопрячь со Switch?"), startPair); return false; }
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
    int cur = pending[unit] ? pending[unit] : u.mhz;
    int next = cur;
    if (dir > 0) { for (int f : list) if (f > cur) { if (f <= limitMhz(unit)) next = f; break; } }
    else { for (auto it = list.rbegin(); it != list.rend(); ++it) if (*it < cur) { next = *it; break; } }
    pending[unit] = next;
}

void openSetting(int i) {
    switch (i) {
        case S_LANG: cfg.ru = !cfg.ru; store(); break;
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
        case S_BRIGHT: appButton(); break;
        case S_SNAP: if (canChange()) ask(tr("Copy the current settings to a snapshot on the Switch SD card?", "Сохранить снимок настроек на SD-карту Switch?"), [] { linkSnapshot(); }); break;
        case S_ABOUT: screen = ABOUT; break;
    }
}

// ---------------------------------------------------------------- drawing helpers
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

int wrap(M5Canvas& c, Font& f, int x, int y, int w, const std::string& s, uint32_t color, bool center = false) {
    std::string line, word;
    auto flush = [&] {
        text(c, f, center ? x + w / 2 : x, y, line, color, center ? textdatum_t::top_center : textdatum_t::top_left);
        y += 13;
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

void graph(M5Canvas& c, int x, int y, int w, int h, int series, float lo, float hi, uint32_t color, const std::string& label, const std::string& value) {
    c.fillRoundRect(x, y, w, h, 3, PANEL);
    text(c, fS, x + 5, y + 3, label, T2);
    text(c, fB, x + w - 5, y + 2, value, T1, textdatum_t::top_right);
    int gx = x + 4, gw = w - 8, gy = y + 15, gh = h - 19;
    for (int i = 0; i <= 2; i++) c.drawFastHLine(gx, gy + gh * i / 2, gw, GRID);
    int span = window == 0 ? 60 : window == 1 ? 120 : HIST;
    int n = std::min(histLen, span), px = -1, py = 0;
    for (int i = 0; i < n; i++) {
        float v = hist[series][histLen - n + i];
        if (v <= -100) { px = -1; continue; }
        int cx = gx + gw - 1 - (n - 1 - i) * (gw - 1) / (span - 1);
        int cy = gy + gh - (int)(std::max(0.0f, std::min(1.0f, (v - lo) / (hi - lo))) * gh);
        if (px >= 0) c.drawLine(px, py, cx, cy, color); else c.drawPixel(cx, cy, color);
        px = cx; py = cy;
    }
}

void tile(M5Canvas& c, int x, int y, int w, int h, uint32_t color, const std::string& label, const std::string& value, const std::string& sub) {
    c.fillRoundRect(x, y, w, h, 3, PANEL);
    c.fillSmoothCircle(x + 7, y + 8, 2, color);
    text(c, fS, x + 12, y + 3, label, T2);
    text(c, fT, x + 6, y + 15, value, T1);
    text(c, fS, x + w - 5, y + h - 13, sub, T2, textdatum_t::top_right);
}

void list(M5Canvas& c, int y0, int rows, const std::vector<std::pair<std::string, std::string>>& items) {
    int top = std::max(0, std::min(cursor - rows / 2, (int)items.size() - rows));
    for (int i = top; i < (int)items.size() && i < top + rows; i++) {
        int y = y0 + (i - top) * 14;
        if (i == cursor) { c.fillRoundRect(3, y, 231, 14, 3, SEL); c.fillRect(3, y, 2, 14, CPU); }
        int rw = width(c, fS, items[i].second);
        text(c, fM, 9, y + 1, cut(c, fM, items[i].first, 218 - rw), i == cursor ? T1 : T2);
        text(c, fS, 229, y + 2, items[i].second, i == cursor ? T1 : T3, textdatum_t::top_right);
    }
    if ((int)items.size() > rows) c.fillRect(236, y0 + top * (rows * 14) / items.size(), 2, rows * rows * 14 / items.size(), T3);
}

void statusBar(M5Canvas& c) {
    c.fillRect(0, 0, 240, 13, BAR);
    int bars = !P->wifiUp() ? 0 : cfg.apMode ? 4 : P->rssi() > -55 ? 4 : P->rssi() > -65 ? 3 : P->rssi() > -75 ? 2 : 1;
    for (int i = 0; i < 4; i++) c.fillRect(3 + i * 3, 9 - i * 2, 2, 2 + i * 2, i < bars ? T1 : T3);
    text(c, fS, 17, 1, cfg.apMode ? "AP" : "Wi-Fi", T2);
    bool on = sh.conn == Conn::Online;
    c.fillSmoothCircle(48, 6, 2, on ? OK : BAD);
    std::string who = on ? sh.name : sh.conn == Conn::Searching ? tr("Searching…", "Поиск…") : tr("No network", "Нет сети");
    text(c, fB, 54, 0, cut(c, fB, who, on ? 205 - 58 - width(c, fS, modeName(sh.live.mode)) : 150), T1);
    if (on) text(c, fS, 205, 1, modeName(sh.live.mode), T2, textdatum_t::top_right);
    int b = P->battery();
    c.drawRect(212, 3, 22, 8, T2);
    c.fillRect(234, 5, 2, 4, T2);
    if (b >= 0) c.fillRect(214, 5, 18 * std::min(b, 100) / 100, 4, b < 20 ? BAD : OK);
}

void footer(M5Canvas& c, const std::string& s) {
    c.fillRect(0, 123, 240, 12, BAR);
    text(c, fS, 120, 123, s, T2, textdatum_t::top_center);
}

void title(M5Canvas& c) {
    text(c, fB, 120, 13, pageName(page), T1, textdatum_t::top_center);
    text(c, fS, 3, 14, std::string("‹ ") + pageName((page + PAGES - 1) % PAGES), T3);
    text(c, fS, 237, 14, std::string(pageName((page + 1) % PAGES)) + " ›", T3, textdatum_t::top_right);
    for (int i = 0; i < PAGES; i++) c.fillRect(120 - PAGES * 4 + i * 8 + 2, 27, 4, 2, i == page ? T1 : GRID);
}

// swmon's power figure comes from the battery fuel gauge: it is the flow into (+) or out of (-) the
// battery. It equals the console's consumption only in handheld mode without a charger.
bool onBattery() { return sh.live.mode == "handheld"; }
std::string flow(float w) {
    if (!sh.live.hasPower) return "—";
    if (onBattery()) return dec(fabsf(w), " W");
    return (w > 0.05f ? "+" : w < -0.05f ? "−" : "") + dec(fabsf(w), " W");
}

// ---------------------------------------------------------------- pages
void unitPage(M5Canvas& c, int unit) {
    const Unit& u = unit == 0 ? sh.live.cpu : unit == 1 ? sh.live.gpu : sh.live.ram;
    uint32_t color = kUnitColor[unit];
    if (level == 1) {
        graph(c, 3, 31, 234, 44, unit, 0, 100, color, tr("load", "загрузка"), num((int)lroundf(u.load), "%"));
        int series = H_TEMP;
        graph(c, 3, 77, 234, 44, series, 20, 90, TEMP, tr("SoC temperature", "температура SoC"), deg(sh.live.tSoc));
        footer(c, tr("↑ back  [ ] time  P pause", "↑ назад  [ ] время  P пауза"));
        return;
    }
    c.fillRoundRect(3, 31, 115, 52, 3, PANEL);
    c.fillRect(3, 31, 3, 52, color);
    text(c, fS, 11, 33, tr("clock, MHz", "частота, МГц"), T2);
    text(c, fXL, 11, 45, num(u.mhz), T1);
    text(c, fS, 11, 70, u.overrideMhz ? tr("manual, until reboot", "вручную, до перезагр.") : tr("by profile", "по профилю"), u.overrideMhz ? PWR : T3);
    c.fillRoundRect(122, 31, 115, 52, 3, PANEL);
    text(c, fS, 129, 33, tr("load", "загрузка"), T2);
    text(c, fT, 231, 31, num((int)lroundf(u.load), "%"), T1, textdatum_t::top_right);
    if (unit == 2) {
        std::string used = sh.live.ramUsed < 0 ? "—" : dec(sh.live.ramUsed / 1024.0f) + " / " + dec(sh.live.ramTotal / 1024.0f, " GB");
        text(c, fS, 129, 50, tr("used ", "занято ") + used, T2);
        text(c, fS, 129, 66, "VDD2 " + num(sh.live.vdd2, " mV"), T2);
    } else {
        text(c, fS, 129, 50, tr("voltage", "напряжение"), T2);
        text(c, fT, 129, 62, num(u.mv, " mV"), T1);
    }
    c.fillRoundRect(3, 86, 234, 35, 3, pending[unit] ? SEL : PANEL);
    text(c, fS, 9, 89, tr("new clock", "новая частота"), T2);
    text(c, fT, 120, 99, "−  " + std::to_string(pending[unit] ? pending[unit] : u.mhz) + "  +", pending[unit] ? T1 : T3, textdatum_t::top_center);
    if (pending[unit]) text(c, fS, 231, 89, tr("Enter apply", "Enter применить"), OK, textdatum_t::top_right);
    footer(c, tr("−+ clock  W to profile  X reset  ↓", "−+ частота  W в профиль  X сброс  ↓"));
}

void pages(M5Canvas& c) {
    const Live& v = sh.live;
    title(c);
    if (sh.conn != Conn::Online && page != PSET) {
        const char* a = !P->wifiUp() ? tr("Waiting for Wi-Fi…", "Жду Wi-Fi…") : tr("Looking for the Switch…", "Ищу Switch…");
        text(c, fT, 120, 40, a, T1, textdatum_t::top_center);
        std::string net = cfg.apMode ? tr("Connect the Switch to ", "Подключи Switch к сети ") + P->apName() : tr("Network: ", "Сеть: ") + (cfg.ssid.empty() ? tr("not set", "не выбрана") : cfg.ssid);
        int y = wrap(c, fS, 10, 64, 220, net, T2, true);
        wrap(c, fS, 10, y + 4, 220, tr("swmon must be running on the Switch (ovlSysmodules).", "На Switch должен быть запущен swmon (ovlSysmodules)."), T3, true);
        footer(c, tr("S settings  H help", "S настройки  H помощь"));
        return;
    }
    switch (page) {
        case OVER:
            if (level == 1) {
                graph(c, 3, 31, 116, 44, H_CPU, 0, 100, CPU, tr("CPU", "ЦП"), num((int)lroundf(v.cpu.load), "%"));
                graph(c, 121, 31, 116, 44, H_GPU, 0, 100, GPU, tr("GPU", "ГП"), num((int)lroundf(v.gpu.load), "%"));
                graph(c, 3, 77, 234, 44, H_TEMP, 20, 90, TEMP, "SoC", deg(v.tSoc));
                footer(c, tr("↑ back  [ ] time  P pause", "↑ назад  [ ] время  P пауза"));
                return;
            }
            tile(c, 3, 31, 76, 44, CPU, tr("CPU", "ЦП"), num(v.cpu.mhz), num((int)lroundf(v.cpu.load), "%"));
            tile(c, 82, 31, 76, 44, GPU, tr("GPU", "ГП"), num(v.gpu.mhz), num((int)lroundf(v.gpu.load), "%"));
            tile(c, 161, 31, 76, 44, RAM, tr("RAM", "ОЗУ"), num(v.ram.mhz), v.ramUsed < 0 ? "" : dec(v.ramUsed / 1024.0f, " GB"));
            tile(c, 3, 77, 76, 44, TEMP, "SoC", deg(v.tSoc), v.fps < 0 ? "" : std::to_string(v.fps) + " FPS");
            tile(c, 82, 77, 76, 44, FAN, tr("Fan", "Вент"), num(v.fan, "%"), "");
            tile(c, 161, 77, 76, 44, PWR, onBattery() ? tr("Draw", "Расход") : tr("To batt.", "В акб"), flow(v.powerW), num((int)lroundf(v.batPct), "%"));
            footer(c, tr("‹› pages  ↓ graphs  H help", "‹› карточки  ↓ графики  H помощь"));
            return;
        case PCPU: unitPage(c, 0); return;
        case PGPU: unitPage(c, 1); return;
        case PRAM: unitPage(c, 2); return;
        case PTEMP:
            if (level == 1) {
                graph(c, 3, 31, 234, 44, H_TEMP, 20, 90, TEMP, "SoC", deg(v.tSoc));
                graph(c, 3, 77, 234, 44, H_FAN, 0, 100, FAN, tr("fan", "вентилятор"), num(v.fan, "%"));
                footer(c, tr("↑ back  [ ] time  P pause", "↑ назад  [ ] время  P пауза"));
                return;
            }
            tile(c, 3, 31, 115, 44, TEMP, "SoC", deg(v.tSoc), "");
            tile(c, 122, 31, 115, 44, FAN, tr("Fan", "Вентилятор"), num(v.fan, "%"), "");
            tile(c, 3, 77, 76, 44, TEMP, tr("Board", "Плата"), deg(v.tPcb), "");
            tile(c, 82, 77, 76, 44, TEMP, tr("Skin", "Корпус"), deg(v.tSkin), "");
            tile(c, 161, 77, 76, 44, TEMP, tr("Battery", "Батарея"), deg(v.tBat), "");
            footer(c, tr("‹› pages  ↓ graphs", "‹› карточки  ↓ графики"));
            return;
        case PPOWER:
            if (level == 1) {
                graph(c, 3, 31, 234, 90, H_POWER, 0, 20, PWR, onBattery() ? tr("console draw, W", "расход консоли, Вт") : tr("battery flow, W", "ток батареи, Вт"), flow(v.powerW));
                footer(c, tr("↑ back  [ ] time  P pause", "↑ назад  [ ] время  P пауза"));
                return;
            }
            tile(c, 3, 31, 115, 44, PWR, onBattery() ? tr("Console draw", "Расход консоли") : tr("Into battery", "В батарею"), flow(v.powerW), "");
            tile(c, 122, 31, 115, 44, PWR, tr("Average", "Среднее"), flow(v.powerAvgW), "");
            tile(c, 3, 77, 115, 44, OK, tr("Battery", "Батарея"), num((int)lroundf(v.batPct), "%"), "");
            tile(c, 122, 77, 115, 44, OK, tr("Voltage", "Напряжение"), num(v.batMv, " mV"), "");
            footer(c, onBattery() ? tr("‹› pages  ↓ graph", "‹› карточки  ↓ график") : tr("On charger the console draw is not measured", "От зарядки расход консоли не измеряется"));
            return;
        case PPROFILE: {
            std::string who = v.tid.empty() ? tr("global profile", "общий профиль") : tr("game ", "игра ") + v.tid;
            text(c, fS, 120, 30, who, T2, textdatum_t::top_center);
            text(c, fS, 122, 43, tr("CPU", "ЦП"), CPU, textdatum_t::top_right);
            text(c, fS, 176, 43, tr("GPU", "ГП"), GPU, textdatum_t::top_right);
            text(c, fS, 230, 43, tr("RAM", "ОЗУ"), RAM, textdatum_t::top_right);
            for (int m = 0; m < 4; m++) {
                int y = 56 + m * 14;
                bool cur = v.mode == kModes[m];
                if (cur) c.fillRoundRect(3, y - 1, 234, 14, 3, SEL);
                text(c, fM, 9, y, modeName(kModes[m]), cur ? T1 : T2);
                for (int k = 0; k < 3; k++)
                    text(c, fM, 122 + k * 54, y, sh.profileOk && sh.profile[m][k] ? std::to_string(sh.profile[m][k]) : "·", cur ? T1 : T2, textdatum_t::top_right);
            }
            text(c, fS, 120, 111, tr("· = not set. Edit on CPU/GPU/RAM, key W", "· = не задано. Менять: ЦП/ГП/ОЗУ, W"), T3, textdatum_t::top_center);
            footer(c, tr("X reset manual clocks", "X сбросить ручные частоты"));
            return;
        }
        case PCHEATS: {
            if (v.tid.empty()) text(c, fM, 120, 60, tr("Start a game on the Switch", "Запусти игру на Switch"), T2, textdatum_t::top_center);
            else if (!sh.cheatsOk) text(c, fM, 120, 60, tr("Reading cheats…", "Читаю читы…"), T2, textdatum_t::top_center);
            else if (sh.cheats.empty())
                wrap(c, fM, 10, 52, 220, sh.hasCheatBuild ? tr("No cheats for this game.", "Для этой игры читов нет.") : tr("No cheat file for this game version on the SD card.", "На SD нет файла читов для этой версии игры."), T2, true);
            else {
                std::vector<std::pair<std::string, std::string>> items;
                for (auto& ch : sh.cheats) items.push_back({ch.name, ch.master ? "master" : ch.on ? tr("ON", "ВКЛ") : "—"});
                cursor = std::min(cursor, (int)items.size() - 1);
                list(c, 31, 6, items);
            }
            footer(c, tr("↑↓ choose  Enter on/off", "↑↓ выбор  Enter вкл/выкл"));
            return;
        }
        case PSET: {
            std::string pass = cfg.apPass;
            std::vector<std::pair<std::string, std::string>> items = {
                {tr("Language", "Язык"), tr("English", "Русский")},
                {tr("Connection", "Связь"), cfg.apMode ? tr("Cardputer network", "Сеть Cardputer") : tr("Home Wi-Fi", "Домашний Wi-Fi")},
                {cfg.apMode ? tr("Cardputer network", "Сеть Cardputer") : tr("Wi-Fi network", "Сеть Wi-Fi"), cut(c, fS, cfg.apMode ? P->apName() : cfg.ssid, 100)},
                {tr("AP password", "Пароль AP"), cut(c, fS, pass, 100)},
                {tr("Switch address", "Адрес Switch"), cfg.manualIp.empty() ? tr("auto ", "авто ") + (sh.conn == Conn::Online ? sh.ip : std::string()) : cfg.manualIp},
                {tr("Pairing", "Сопряжение"), sh.paired ? tr("paired", "есть") : tr("none", "нет")},
                {tr("Brightness", "Яркость"), std::to_string((cfg.brightness + 1) * 25) + "%"},
                {tr("Snapshot on Switch", "Снимок настроек"), ""},
                {tr("About", "О программе"), APP_VERSION}};
            list(c, 31, 6, items);
            footer(c, tr("↑↓ choose  Enter open  Esc back", "↑↓ выбор  Enter открыть  Esc назад"));
            return;
        }
    }
}

// ---------------------------------------------------------------- full screens
void header(M5Canvas& c, const std::string& s) {
    c.fillRect(0, 0, 240, 16, BAR);
    text(c, fB, 6, 1, cut(c, fB, s, 228), T1);
}

void choice(M5Canvas& c, int y, bool sel, const std::string& a, const std::string& b) {
    c.fillRoundRect(6, y, 228, 40, 4, sel ? SEL : PANEL);
    if (sel) c.fillRect(6, y, 3, 40, CPU);
    text(c, fT, 16, y + 2, a, T1);
    text(c, fS, 16, y + 23, b, T2);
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
            float row[H_COUNT] = {v.cpu.load, v.gpu.load, v.ram.load, v.tSoc, (float)v.fan, v.hasPower ? fabsf(v.powerW) : -999};
            for (int i = 0; i < H_COUNT; i++) hist[i][histLen] = (i < H_TEMP && row[i] < 0) ? -999 : row[i];
            histLen++;
        }
        // Thermal guard: drop manual clocks at 80 °C (game profiles are not touched).
        const Live& v = sh.live;
        if (v.tSoc >= 80 && sh.paired && (v.cpu.overrideMhz || v.gpu.overrideMhz || v.ram.overrideMhz) && P->ms() - guardAt > 10000) {
            guardAt = P->ms();
            linkOverrideClear();
            say(tr("80°C: manual clocks removed", "80°C: ручные частоты сняты"), BAD);
        }
    }

    std::string n = linkTakeNotice();
    if (!n.empty()) {
        if (n == "ok:applied") say(tr("Applied until reboot", "Применено до перезагрузки"));
        else if (n == "ok:reset") say(tr("Manual clocks removed", "Ручные частоты сняты"));
        else if (n == "ok:saved") say(tr("Saved to the profile", "Записано в профиль"));
        else if (n == "ok:snapshot") say(tr("Snapshot saved on the SD card", "Снимок сохранён на SD"));
        else if (n == "ok:paired") { say(tr("Paired", "Сопряжено")); if (screen == PAIRING) screen = MAIN; }
        else if (n == "ok:unpaired") say(tr("Pairing removed", "Сопряжение удалено"));
        else if (n == "over_limit") say(tr("Above the safe limit", "Выше безопасного предела"), BAD);
        else if (n == "not_in_freq_list") say(tr("Clock not allowed here", "Эта частота сейчас недоступна"), BAD);
        else if (n == "unauthorized") say(tr("Pair again", "Нужно сопрячь заново"), BAD);
        else if (n == "hoc_unavailable") say(tr("Horizon OC is not running", "Horizon OC не отвечает"), BAD);
        else if (n == "no_answer") say(tr("The Switch does not answer", "Switch не отвечает"), BAD);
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
        case ABOUT:
            screen = MAIN;
            return;
        default: break;
    }

    // main pages
    if (ch == 'h') { screen = HELP; return; }
    if (ch == 's') { goPage(PSET); return; }
    if (ch >= '1' && ch <= '9') { goPage(ch - '1'); return; }
    if (k.left) { goPage(page - 1); return; }
    if (k.right) { goPage(page + 1); return; }
    if (esc || (k.back && page != PCPU && page != PGPU && page != PRAM)) {
        if (level) level = 0; else goPage(OVER);
        return;
    }
    if (ch == 'p') { paused = !paused; say(paused ? tr("Graphs paused", "Графики на паузе") : tr("Graphs running", "Графики идут")); return; }
    if (ch == '[' && window > 0) window--;
    if (ch == ']' && window < 2) window++;
    if (ch == '[' || ch == ']') { say(window == 0 ? tr("1 minute", "1 минута") : window == 1 ? tr("2 minutes", "2 минуты") : tr("5 minutes", "5 минут")); return; }

    if (page == PSET) {
        if (k.up && cursor > 0) cursor--;
        if (k.down && cursor + 1 < S_COUNT) cursor++;
        if (k.enter) openSetting(cursor);
        return;
    }
    if (page == PCHEATS) {
        if (k.up && cursor > 0) cursor--;
        if (k.down && cursor + 1 < (int)sh.cheats.size()) cursor++;
        if (k.enter && cursor < (int)sh.cheats.size() && !sh.cheats[cursor].master && canChange())
            linkSetCheat(sh.cheats[cursor].id, !sh.cheats[cursor].on);
        return;
    }
    if (k.down) { if (page != PPROFILE) level = 1; return; }
    if (k.up) { level = 0; return; }
    if (ch == 'x' && (page == PPROFILE || page == OVER)) { if (canChange()) linkOverrideClear(); return; }

    if (page >= PCPU && page <= PRAM && !level && sh.conn == Conn::Online) {
        int u = page - PCPU;
        if (ch == '-' || ch == '_') stepTarget(u, -1);
        if (ch == '=' || ch == '+') stepTarget(u, +1);
        if (k.back) pending[u] = 0;
        if (k.enter && pending[u] && canChange()) { linkOverride(u, pending[u]); pending[u] = 0; }
        if (ch == 'x' && canChange()) { linkOverride(u, 0); pending[u] = 0; }
        if (ch == 'w') {
            int mhz = pending[u] ? pending[u] : (u == 0 ? sh.live.cpu : u == 1 ? sh.live.gpu : sh.live.ram).mhz;
            if (mhz && canChange()) {
                std::string what = std::string(pageName(page)) + " " + std::to_string(mhz) + (cfg.ru ? " МГц" : " MHz");
                std::string where = std::string(modeName(sh.live.mode)) + ", " + (sh.live.tid.empty() ? tr("global profile", "общий профиль") : tr("this game", "эта игра"));
                ask(what + tr(" → profile: ", " → в профиль: ") + where + "?", [u, mhz] { linkSaveProfile(u, mhz); pending[u] = 0; });
            }
        }
    }
}

void appDraw(M5Canvas& c) {
    c.fillScreen(BG);
    switch (screen) {
        case MAIN:
            statusBar(c);
            pages(c);
            break;
        case LANG:
            header(c, APP_NAME);
            choice(c, 24, cursor == 0, "1  English", "default");
            choice(c, 72, cursor == 1, "2  Русский", "язык интерфейса");
            footer(c, "1 / 2   ↑↓   Enter");
            break;
        case MODE:
            header(c, tr("How to connect?", "Как соединить со Switch?"));
            choice(c, 24, cursor == 0, tr("1  Home Wi-Fi", "1  Домашняя сеть"), tr("Both join the same router", "оба в сети роутера"));
            choice(c, 72, cursor == 1, tr("2  Cardputer network", "2  Сеть Cardputer"), tr("The Switch joins the Cardputer", "Switch подключается к Cardputer"));
            footer(c, tr("1 / 2 choose  Enter next  Esc back", "1 / 2 выбор  Enter далее  Esc назад"));
            break;
        case SCAN: {
            header(c, tr("Wi-Fi networks (2.4 GHz)", "Сети Wi-Fi (2,4 ГГц)"));
            if (scanning) text(c, fT, 120, 56, tr("Scanning…", "Ищу сети…"), T1, textdatum_t::top_center);
            else if (nets.empty()) text(c, fM, 120, 56, tr("Nothing found. R to retry", "Ничего нет. R — повторить"), T2, textdatum_t::top_center);
            else {
                std::vector<std::pair<std::string, std::string>> items;
                for (auto& n : nets) items.push_back({n.ssid, std::to_string(n.rssi) + " dBm"});
                list(c, 22, 7, items);
            }
            footer(c, tr("Enter join  R rescan  M by name", "Enter выбрать  R заново  M вручную"));
            break;
        }
        case TEXT: {
            header(c, textTitle);
            c.fillRoundRect(6, 40, 228, 26, 4, PANEL);
            std::string shown = textSecret ? std::string() : textValue;
            if (textSecret) for (char ch : textValue) if ((ch & 0xC0) != 0x80) shown += "•";
            while (width(c, fT, shown) > 214 && !shown.empty()) {
                size_t n = 1;
                while (n < shown.size() && (shown[n] & 0xC0) == 0x80) n++;
                shown.erase(0, n);
            }
            text(c, fT, 12, 43, shown + "_", T1);
            if (textSecret || textTitle.find(tr("Password", "Пароль")) == 0)
                text(c, fS, 120, 76, tr("Tab shows / hides", "Tab — показать / скрыть"), T3, textdatum_t::top_center);
            footer(c, tr("Enter OK  Del erase  Esc (`) cancel", "Enter ОК  Del стереть  Esc (`) отмена"));
            break;
        }
        case APINFO: {
            header(c, tr("Connect the Switch", "Подключи Switch"));
            text(c, fS, 10, 22, tr("Switch: System Settings › Internet", "Switch: Настройки › Интернет"), T2);
            c.fillRoundRect(6, 38, 228, 44, 4, PANEL);
            text(c, fS, 14, 44, tr("Network", "Сеть"), T2);
            text(c, fB, 226, 42, P->apName(), T1, textdatum_t::top_right);
            text(c, fS, 14, 64, tr("Password", "Пароль"), T2);
            text(c, fB, 226, 62, cfg.apPass, T1, textdatum_t::top_right);
            int n = P->apClients();
            text(c, fM, 120, 92, n ? tr("Device connected ✓", "Устройство подключено ✓") : tr("Waiting…", "Жду подключения…"), n ? OK : T2, textdatum_t::top_center);
            footer(c, tr("Enter done", "Enter готово"));
            break;
        }
        case PAIRING: {
            header(c, tr("Pairing", "Сопряжение"));
            if (sh.pair == Pair::Failed) {
                text(c, fT, 120, 48, tr("Not confirmed", "Не подтверждено"), BAD, textdatum_t::top_center);
                footer(c, tr("Enter retry  Esc back", "Enter повторить  Esc назад"));
            } else {
                text(c, fM, 120, 24, tr("On the Switch, hold", "На Switch зажми"), T2, textdatum_t::top_center);
                text(c, fT, 120, 46, "ZL + ZR", T1, textdatum_t::top_center);
                text(c, fM, 120, 70, tr("and press", "и нажми"), T2, textdatum_t::top_center);
                text(c, fT, 120, 90, "−", T1, textdatum_t::top_center);
                footer(c, tr("Waiting…  Esc back", "Жду…  Esc назад"));
            }
            break;
        }
        case CONFIRM:
            header(c, tr("Confirm", "Подтверждение"));
            wrap(c, fM, 10, 36, 220, confirmText, T1, true);
            footer(c, tr("Enter yes    Esc no", "Enter да    Esc нет"));
            break;
        case HELP: {
            header(c, tr("Keys", "Клавиши"));
            const char* rows[][2] = {{", /", tr("previous / next page", "карточки назад / вперёд")}, {"; .", tr("up / down, graphs", "вверх / вниз, графики")},
                {"1-9", tr("jump to page", "переход на карточку")}, {"- =", tr("choose a clock, Enter apply", "выбрать частоту, Enter — да")},
                {"W / X", tr("to profile / reset manual", "в профиль / сброс ручной")}, {"[ ] P", tr("graph time / pause", "время графика / пауза")},
                {"S  Esc", tr("settings / back (` key)", "настройки / назад (клавиша `)")}, {"G0", tr("brightness", "яркость")}};
            for (int i = 0; i < 8; i++) {
                text(c, fB, 8, 18 + i * 13, rows[i][0], T1);
                text(c, fS, 62, 19 + i * 13, rows[i][1], T2);
            }
            footer(c, tr("any key: back", "любая клавиша — назад"));
            break;
        }
        case ABOUT: {
            header(c, APP_NAME " " APP_VERSION);
            std::string s = "swmon " + (sh.swmon.empty() ? "—" : sh.swmon) + "  ·  " + sh.model + "\nFW " + sh.fw + "  ·  Atmosphere " + sh.ams + "\nHorizon OC " + sh.hoc + "\nIP " + sh.ip +
                            "\ngithub.com/chemobook/NXCockpit\nGPL-2.0";
            wrap(c, fM, 8, 24, 224, s, T2);
            footer(c, tr("any key: back", "любая клавиша — назад"));
            break;
        }
    }
    if (toastUntil && (int32_t)(toastUntil - P->ms()) > 0) {
        int w = std::min(236, width(c, fB, toast) + 16);
        c.fillRoundRect(120 - w / 2, 104, w, 17, 4, toastColor);
        text(c, fB, 120, 105, toast, 0x000000, textdatum_t::top_center);
    }
}
