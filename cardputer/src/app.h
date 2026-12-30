// The whole interface: screens, keys, graphs. Draws into a 240x135 sprite.
#pragma once
#include <M5GFX.h>
#include <string>
#include <vector>

struct Settings {
    bool ru = false, apMode = false, setupDone = false;
    bool expert = false;  // screen mode: false = simple (bars and percent), true = expert (MHz and details); key V
    std::string ssid, pass, apPass, manualIp, lastIp, token;
    int brightness = 2;  // 0..3
};

struct WifiNet { std::string ssid; int rssi; bool open; };

struct Platform {
    virtual uint32_t ms() = 0;
    virtual void save(const Settings&) = 0;
    virtual void applyWifi(const Settings&) = 0;   // (re)connect as client or start the access point
    virtual bool wifiUp() = 0;
    virtual int rssi() = 0;                        // client mode
    virtual std::string localIp() = 0;
    virtual int apClients() = 0;
    virtual std::string apName() = 0;
    virtual void scanStart() = 0;
    virtual bool scanResult(std::vector<WifiNet>& out) = 0;  // true when finished
    virtual int battery() = 0;                     // Cardputer, percent, <0 unknown
    virtual bool usbHost() { return false; }       // plugged into a computer, so charging
    virtual void brightness(int level) = 0;
    virtual ~Platform() {}
};

struct Key {
    char ch = 0;  // printable character, 0 for special keys
    bool enter = false, back = false, esc = false, up = false, down = false, left = false, right = false, tab = false;
};

void appBegin(Platform* p, const Settings& s);
void appKey(Key k);
void appSetWifi(const std::string& ssid, const std::string& pass);  // join a home network
void appForgetAddress();         // drop the typed and saved Switch address, search again
void appButton();               // G0: brightness
void appTick();                 // call every loop
void appDraw(M5Canvas& c);
bool appTyping();               // text entry is open: ; . , / are letters, not arrows
