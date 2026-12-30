// Computer simulator: runs the same app.cpp/link.cpp against swmon_mock.py or swmon-host
// and writes screenshots. Usage: sim <script> <outdir>. Script lines:
//   wait <ms> | key <name|char> | type <text> | shot <name> | expect <substring of state>
#include "../src/app.h"
#include "../src/link.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

struct Host : Platform {
    Settings saved;
    uint32_t ms() override { using namespace std::chrono; return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count(); }
    void save(const Settings& s) override { saved = s; }
    void applyWifi(const Settings&) override {}
    bool wifiUp() override { return true; }
    int rssi() override { return -52; }
    std::string localIp() override { return "127.0.0.50"; }
    int apClients() override { return 0; }
    std::string apName() override { return "NXCockpit-4F2A"; }
    void scanStart() override {}
    bool scanResult(std::vector<WifiNet>& o) override { o = {{"HomeNet", -52, false}, {"Корабль-2G", -63, false}, {"Cafe", -78, true}}; return true; }
    int battery() override { return 78; }
    bool usbHost() override { return getenv("SIM_USB"); }
    void brightness(int) override {}
} host;

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    M5Canvas c;
    c.setColorDepth(16);
    c.createSprite(240, 135);
    Settings s;
    const char* lang = getenv("SIM_LANG");
    if (const char* ip = getenv("SIM_IP")) { s.setupDone = true; s.manualIp = ip; s.ssid = "HomeNet"; }
    s.ru = lang && std::string(lang) == "ru";
    s.apPass = "nx-12345678";
    appBegin(&host, s);
    auto run = [&](int ms) { uint32_t end = host.ms() + ms; while ((int32_t)(end - host.ms()) > 0) { appTick(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); } };
    std::ifstream in(argv[1]);
    std::string line;
    int failed = 0;
    while (std::getline(in, line)) {
        std::istringstream is(line);
        std::string cmd, arg;
        is >> cmd;
        std::getline(is >> std::ws, arg);
        if (cmd == "wait") run(std::stoi(arg));
        else if (cmd == "key") {
            Key k;
            if (arg == "enter") k.enter = true; else if (arg == "up") k.up = true; else if (arg == "down") k.down = true;
            else if (arg == "left") k.left = true; else if (arg == "right") k.right = true; else if (arg == "esc") k.esc = true;
            else if (arg == "back") k.back = true; else k.ch = arg[0];
            appKey(k);
            run(150);
        } else if (cmd == "type") { for (char ch : arg) { Key k; k.ch = ch; appKey(k); } run(100); }
        else if (cmd == "shot") {
            appDraw(c);
            std::ofstream o(std::string(argv[2]) + "/" + arg + ".ppm", std::ios::binary);
            o << "P6\n240 135\n255\n";
            for (int y = 0; y < 135; y++)
                for (int x = 0; x < 240; x++) { auto p = c.readPixelRGB(x, y); o.put(p.r).put(p.g).put(p.b); }
        } else if (cmd == "expect") {
            Shared st = linkGet();
            std::ostringstream d;
            d << "found=" << st.found << " conn=" << (int)st.conn << " paired=" << st.paired << " cpu=" << st.live.cpu.mhz << " cpuov=" << st.live.cpu.overrideMhz
              << " gpu=" << st.live.gpu.mhz << " ramov=" << st.live.ram.overrideMhz << " prof_hh_cpu=" << st.profile[0][0] << " prof_hh_gpu=" << st.profile[0][1];
            for (auto& ch : st.cheats) if (ch.on) d << " on=" << ch.id;
            bool ok = (" " + d.str() + " ").find(" " + arg + " ") != std::string::npos;
            printf("%s %s   [%s]\n", ok ? "PASS" : "FAIL", arg.c_str(), d.str().c_str());
            failed += !ok;
        }
    }
    fflush(stdout);
    _Exit(failed ? 1 : 0);
}
