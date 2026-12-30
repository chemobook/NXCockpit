// Cardputer ADV: screen, keyboard, Wi-Fi (client or access point), settings in flash.
#include <Arduino.h>
#include <DNSServer.h>
#include <M5Cardputer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <algorithm>
#include "app.h"
#include "config.h"
#include "link.h"

namespace {
Preferences prefs;
M5Canvas canvas(&M5Cardputer.Display);
DNSServer dns;
WebServer web(80);
bool apOn = false;
int lastBright = -1;

// Without internet the Switch only stays on a network that answers its connection test.
void conntest() {
    web.sendHeader("X-Organization", "Nintendo");
    web.send(200, "text/plain", "ok");
}

struct Cardputer : Platform {
    String apSsid;
    uint32_t ms() override { return millis(); }
    void save(const Settings& s) override {
        prefs.putBool("ru", s.ru); prefs.putBool("apmode", s.apMode); prefs.putBool("done", s.setupDone);
        prefs.putString("ssid", s.ssid.c_str()); prefs.putString("pass", s.pass.c_str()); prefs.putString("appass", s.apPass.c_str());
        prefs.putString("ip", s.manualIp.c_str()); prefs.putString("lastip", s.lastIp.c_str()); prefs.putString("token", s.token.c_str());
        prefs.putInt("bright", s.brightness); prefs.putBool("expert", s.expert);
    }
    void applyWifi(const Settings& s) override {
        if (apOn) { web.stop(); dns.stop(); WiFi.softAPdisconnect(true); apOn = false; }
        WiFi.disconnect(true);
        delay(100);
        if (s.apMode) {
            WiFi.mode(WIFI_AP);
            apOn = WiFi.softAP(apSsid.c_str(), s.apPass.c_str());
            dns.start(53, "*", WiFi.softAPIP());
            web.onNotFound(conntest);
            web.begin();
        } else {
            WiFi.mode(WIFI_STA);
            WiFi.setSleep(false);
            WiFi.setAutoReconnect(true);
            if (!s.ssid.empty()) WiFi.begin(s.ssid.c_str(), s.pass.c_str());
        }
    }
    bool wifiUp() override { return apOn || WiFi.status() == WL_CONNECTED; }
    int rssi() override { return WiFi.RSSI(); }
    std::string localIp() override { return (apOn ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str(); }
    int apClients() override { return apOn ? WiFi.softAPgetStationNum() : 0; }
    std::string apName() override { return apSsid.c_str(); }
    void scanStart() override {
        if (apOn) return;
        WiFi.mode(WIFI_STA);
        if (WiFi.status() != WL_CONNECTED) WiFi.disconnect();  // a pending connect blocks scanning
        WiFi.scanDelete();
        WiFi.scanNetworks(true);
    }
    bool scanResult(std::vector<WifiNet>& out) override {
        int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_RUNNING) return false;
        out.clear();
        for (int i = 0; i < n; i++) {
            std::string ssid = WiFi.SSID(i).c_str();
            bool seen = ssid.empty();
            for (auto& x : out) seen |= x.ssid == ssid;
            if (!seen) out.push_back({ssid, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
        }
        std::sort(out.begin(), out.end(), [](const WifiNet& a, const WifiNet& b) { return a.rssi > b.rssi; });
        WiFi.scanDelete();
        return true;
    }
    int battery() override { return M5Cardputer.Power.getBatteryLevel(); }
    // The ADV board has no charge sensor. A computer on the USB port is the one case that can be seen.
    bool usbHost() override { return HWCDC::isPlugged(); }
    void brightness(int level) override {
        if (level == lastBright) return;
        lastBright = level;
        const int v[4] = {25, 70, 140, 255};
        M5Cardputer.Display.setBrightness(v[level & 3]);
    }
} board;

Settings load() {
    Settings s;
    s.ru = prefs.getBool("ru", false); s.apMode = prefs.getBool("apmode", false); s.setupDone = prefs.getBool("done", false);
    s.ssid = prefs.getString("ssid", "").c_str(); s.pass = prefs.getString("pass", "").c_str(); s.apPass = prefs.getString("appass", "").c_str();
    s.manualIp = prefs.getString("ip", "").c_str(); s.lastIp = prefs.getString("lastip", "").c_str(); s.token = prefs.getString("token", "").c_str();
    s.brightness = prefs.getInt("bright", 2); s.expert = prefs.getBool("expert", false);
    if (s.apPass.size() < 8) {
        WiFi.mode(WIFI_STA);  // radio on: esp_random() is then truly random
        s.apPass = "nx-" + std::to_string(10000000 + esp_random() % 90000000);
        prefs.putString("appass", s.apPass.c_str());
    }
    return s;
}

void handleKeys() {
    static std::vector<char> before;
    static bool enterWas = false, delWas = false, tabWas = false;
    if (!M5Cardputer.Keyboard.isChange()) return;
    if (!M5Cardputer.Keyboard.isPressed()) { before.clear(); enterWas = delWas = tabWas = false; return; }
    auto st = M5Cardputer.Keyboard.keysState();
    bool typing = appTyping();
    Key k;
    k.enter = st.enter && !enterWas; k.back = (st.backspace || st.del) && !delWas; k.tab = st.tab && !tabWas;
    k.up = st.up; k.down = st.down; k.left = st.left; k.right = st.right; k.esc = st.esc;
    enterWas = st.enter; delWas = st.backspace || st.del; tabWas = st.tab;
    if (k.enter || k.back || k.tab || k.up || k.down || k.left || k.right || k.esc) appKey(k);
    else {
        for (char c : st.word) {
            if (std::find(before.begin(), before.end(), c) != before.end()) continue;  // still held
            Key p;
            if (!typing && (c == ';' || c == ':')) p.up = true;
            else if (!typing && (c == '.' || c == '>')) p.down = true;
            else if (!typing && (c == ',' || c == '<')) p.left = true;
            else if (!typing && (c == '/' || c == '?')) p.right = true;
            else p.ch = c;
            appKey(p);
        }
        if (st.space && typing && std::find(st.word.begin(), st.word.end(), ' ') == st.word.end()) { Key p; p.ch = ' '; appKey(p); }
    }
    before = st.word;
}
// Test console on the USB port (115200): lets a computer press keys and read the screen.
//   state | shot | key <up|down|left|right|enter|esc|back|tab|char> | type <text> | wifi <ssid><TAB><password>
void serialKey(const String& a) {
    Key k;
    if (a == "up") k.up = true; else if (a == "down") k.down = true; else if (a == "left") k.left = true;
    else if (a == "right") k.right = true; else if (a == "enter") k.enter = true; else if (a == "esc") k.esc = true;
    else if (a == "back") k.back = true; else if (a == "tab") k.tab = true; else if (a.length()) k.ch = a[0]; else return;
    appKey(k);
}

void serialCommand(const String& line) {
    int sp = line.indexOf(' ');
    String cmd = sp < 0 ? line : line.substring(0, sp), arg = sp < 0 ? String() : line.substring(sp + 1);
    if (cmd == "key") serialKey(arg);
    else if (cmd == "forget") appForgetAddress();
    else if (cmd == "rot") {  // screen orientation, kept in flash
        prefs.putInt("rot", arg.toInt() & 3);
        M5Cardputer.Display.setRotation(arg.toInt() & 3);
        M5Cardputer.Display.fillScreen(0);
    } else if (cmd == "screen") {
        Serial.printf("SCREEN board=%d rot=%d w=%d h=%d\n", (int)M5.getBoard(), (int)M5Cardputer.Display.getRotation(),
                      (int)M5Cardputer.Display.width(), (int)M5Cardputer.Display.height());
        return;
    }
    else if (cmd == "type") { for (size_t i = 0; i < arg.length(); i++) { Key k; k.ch = arg[i]; appKey(k); } }
    else if (cmd == "wifi") appSetWifi(arg.substring(0, arg.indexOf('\t')).c_str(), arg.indexOf('\t') < 0 ? "" : arg.substring(arg.indexOf('\t') + 1).c_str());
    else if (cmd == "shot") {
        appDraw(canvas);
        Serial.println("SHOT 240 135");
        for (int y = 0; y < 135; y++) {
            char row[240 * 4 + 1];
            for (int x = 0; x < 240; x++) snprintf(row + x * 4, 5, "%04X", (unsigned)canvas.readPixel(x, y));
            Serial.println(row);
        }
        Serial.println("END");
        return;
    } else if (cmd == "state") {
        Shared s = linkGet();
        Serial.printf("STATE conn=%d paired=%d seq=%u wifi=%d ip=%s switch=%s found=%s swmon=%s mode=%s cpu=%d cpuov=%d gpu=%d gpuov=%d ram=%d ramov=%d soc=%.1f fan=%d cheats=%u heap=%u minheap=%u\n",
                      (int)s.conn, s.paired, (unsigned)s.seq, (int)WiFi.status(), WiFi.localIP().toString().c_str(), s.ip.c_str(), s.found.c_str(), s.swmon.c_str(), s.live.mode.c_str(),
                      s.live.cpu.mhz, s.live.cpu.overrideMhz, s.live.gpu.mhz, s.live.gpu.overrideMhz, s.live.ram.mhz, s.live.ram.overrideMhz, s.live.tSoc, s.live.fan,
                      (unsigned)s.cheats.size(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
        return;
    }
    Serial.println("OK");
}

void handleSerial() {
    static String line;
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n') { serialCommand(line); line = ""; }
        else if (c != '\r' && line.length() < 200) line += c;
    }
}
}  // namespace

void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    Serial.begin(115200);
    canvas.setColorDepth(16);
    canvas.createSprite(240, 135);
    prefs.begin("nxcockpit");
    // The M5Stack examples use rotation 1 for landscape, but on a real Cardputer ADV built with these
    // libraries rotation 1 came out 135x240 (sideways) and rotation 0 upright. Go by the reported size.
    int rot = prefs.getInt("rot", -1);
    if (rot < 0) {
        M5Cardputer.Display.setRotation(1);
        rot = M5Cardputer.Display.width() > M5Cardputer.Display.height() ? 1 : 0;
    }
    M5Cardputer.Display.setRotation(rot);
    Settings s = load();
    char name[24];
    snprintf(name, sizeof name, APP_NAME "-%04X", (unsigned)(ESP.getEfuseMac() >> 32) & 0xFFFF);
    board.apSsid = name;
    appBegin(&board, s);
}

void loop() {
    static uint32_t drawn = 0;
    M5Cardputer.update();
    handleKeys();
    handleSerial();
    if (M5Cardputer.BtnA.wasPressed()) appButton();
    if (apOn) { dns.processNextRequest(); web.handleClient(); }
    appTick();
    if (millis() - drawn >= 100) {
        drawn = millis();
        appDraw(canvas);
        canvas.pushSprite(0, 0);
    }
    delay(5);
}
