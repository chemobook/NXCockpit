#include "link.h"
#include "config.h"
#include <ArduinoJson.h>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <functional>
#include <mutex>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#ifdef ARDUINO
#include <Arduino.h>
#include <esp_pthread.h>
static uint32_t nowMs() { return millis(); }
#else
#include <chrono>
static uint32_t nowMs() {
    using namespace std::chrono;
    return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

const char* const kModes[4] = {"handheld", "charging_usb", "charging_official", "docked"};
static const char* kKeys[3] = {"cpu_mhz", "gpu_mhz", "ram_mhz"};

namespace {
std::mutex mx;
Shared S;
std::deque<std::function<void()>> jobs;  // run in the link thread
bool netUp = false, watchCheats = false, watchUv = false, retarget = false;
uint32_t nextUv = 0;
std::string manualIp, lastIp, beaconIp, localIp, pairId;
int misses = 0;
int ws = -1, beacon = -1;
std::string wsBuf;
uint32_t lastData = 0, nextTry = 0, nextPair = 0, pairEnd = 0, nextCheats = 0, nextProfile = 0, nextFreqs = 0;
std::string freqsFor, profileFor, cheatsFor;

void notice(const std::string& n) { std::lock_guard<std::mutex> l(mx); S.notice = n; }

bool waitFd(int fd, bool write, int ms) {
    fd_set s; FD_ZERO(&s); FD_SET(fd, &s);
    timeval tv{ms / 1000, (ms % 1000) * 1000};
    return select(fd + 1, write ? nullptr : &s, write ? &s : nullptr, nullptr, &tv) > 0;
}

int dial(const std::string& ip) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(SWMON_PORT);
    if (inet_pton(AF_INET, ip.c_str(), &a.sin_addr) != 1) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    if (connect(fd, (sockaddr*)&a, sizeof a) < 0) {
        int e = 0; socklen_t n = sizeof e;
        if (errno != EINPROGRESS || !waitFd(fd, true, 3500) || getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &n) < 0 || e) {
            close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, fl);
    return fd;
}

bool sendAll(int fd, const std::string& d) {
    size_t off = 0;
    while (off < d.size()) {
        if (!waitFd(fd, true, 2000)) return false;
        int n = send(fd, d.data() + off, d.size() - off, MSG_NOSIGNAL);
        if (n <= 0) return false;
        off += n;
    }
    return true;
}

// Returns the HTTP status (0 = no answer) and parses the JSON body.
int http(const char* method, const std::string& path, const std::string& body, JsonDocument& out) {
    std::string ip, token;
    { std::lock_guard<std::mutex> l(mx); ip = S.ip; token = S.token; }
    int fd = dial(ip);
    if (fd < 0) return 0;
    std::string req = std::string(method) + " " + path + " HTTP/1.1\r\nHost: " + ip + "\r\nConnection: close\r\n";
    if (!token.empty()) req += "Authorization: Bearer " + token + "\r\n";
    req += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    std::string in;
    bool sent = sendAll(fd, req);
    if (sent) {
        char buf[512];
        uint32_t end = nowMs() + 4000;
        while (in.size() < 32768 && (int32_t)(end - nowMs()) > 0) {
            if (!waitFd(fd, false, 200)) continue;
            int n = recv(fd, buf, sizeof buf, 0);
            if (n <= 0) break;
            in.append(buf, n);
        }
    }
    close(fd);
    size_t p = in.find("\r\n\r\n");
    if (in.size() < 12 || p == std::string::npos) return sent ? -1 : 0;  // -1: it may have arrived
    out.clear();
    if (deserializeJson(out, in.c_str() + p + 4)) return 0;  // cut off on the way: a half list is worse than none
    return atoi(in.c_str() + 9);
}

// A request that changes something: report the result on screen.
bool change(const char* method, const std::string& path, const std::string& body, const char* okNotice) {
    JsonDocument d;
    int code = http(method, path, body, d);
    // 0: nothing was sent, so asking again cannot do it twice
    for (int i = 0; code == 0 && i < 2; i++) code = http(method, path, body, d);
    if (code == 200) { if (okNotice) notice(okNotice); return true; }
    if (code == 401) {
        std::lock_guard<std::mutex> l(mx);
        S.paired = false; S.pair = Pair::None; S.notice = "unauthorized";
        return false;
    }
    notice(code > 0 ? std::string(d["error"] | "internal") : code ? "no_reply" : "no_answer");
    return false;
}

void parseUnit(JsonVariantConst j, Unit& u) {
    u.mhz = j["mhz"] | 0;
    u.targetMhz = j["target_mhz"] | 0;
    u.overrideMhz = j["override_mhz"] | 0;
    u.mv = j["mv"] | -1;
    u.load = j["load_pct"] | -1.0f;
}

void parseState(const char* text, size_t len) {
    JsonDocument d;
    if (deserializeJson(d, text, len) || !d["cpu"].is<JsonObject>()) return;
    Live v;
    v.mode = d["mode"] | "handheld";
    v.tid = d["app"]["tid"] | "";
    parseUnit(d["cpu"], v.cpu); parseUnit(d["gpu"], v.gpu); parseUnit(d["ram"], v.ram);
    v.ramUsed = d["ram"]["used_mb"] | -1; v.ramTotal = d["ram"]["total_mb"] | -1;
    v.vdd2 = d["ram"]["vdd2_mv"] | -1; v.vddq = d["ram"]["vddq_mv"] | -1;
    v.socMv = d["soc_mv"] | -1;
    JsonVariantConst t = d["temp"];
    v.tSoc = t["soc_c"] | -999.0f; v.tPcb = t["pcb_c"] | -999.0f; v.tSkin = t["skin_c"] | -999.0f;
    v.tBat = t["battery_c"] | -999.0f; v.tDram = t["dram_c"] | -999.0f;
    v.tCpu = t["cpu_c"] | -999.0f; v.tGpu = t["gpu_c"] | -999.0f;
    v.fan = d["fan_pct"] | -1;
    v.fps = d["fps"] | -1;
    JsonVariantConst p = d["power"];
    v.hasPower = !p["now_mw"].isNull();
    v.powerW = (p["now_mw"] | 0) / 1000.0f;
    v.powerAvgW = (p["avg_mw"] | 0) / 1000.0f;
    v.batPct = p["battery_pct"] | -1.0f;
    v.batMv = p["battery_mv"] | -1;
    if (!d["governor"].isNull()) { v.gov[0] = d["governor"]["cpu"] | false; v.gov[1] = d["governor"]["gpu"] | false; }
    v.extras = d["pads"].is<JsonArrayConst>();
    for (JsonVariantConst p : d["pads"].as<JsonArrayConst>()) {
        if (v.pads.size() >= 9) break;
        PadInfo i;
        i.player = p["player"] | 0; i.battery = p["battery"] | -1; i.type = p["type"] | "other";
        i.conn = p["conn"] | "unknown"; i.charging = p["charging"] | false;
        v.pads.push_back(i);
    }
    v.charger = d["charger"] | "";
    v.net = d["net"]["type"] | "";
    v.wifiBars = d["net"]["wifi_bars"] | -1;
    v.renderHeight = d["display"]["render_height"] | -1;
    v.refreshHz = d["display"]["refresh_hz"] | -1;
    if (!d["usb30"]["running"].isNull()) v.usb30 = d["usb30"]["running"] | false;
    if (!d["usb30"]["saved"].isNull()) v.usb30Saved = d["usb30"]["saved"] | false;
    if (!d["autostart"].isNull()) v.autostart = d["autostart"] | false;
    if (!d["unlock"].isNull()) v.unlock = d["unlock"] | false;
    v.uvTrial = d["uv_trial"] | "";
    std::lock_guard<std::mutex> l(mx);
    S.live = v;
    S.seq++;
}

void dropLive() {
    if (ws >= 0) close(ws);
    ws = -1;
    wsBuf.clear();
    std::lock_guard<std::mutex> l(mx);
    S.conn = netUp ? Conn::Searching : Conn::Offline;
}

bool loadFreqs() {
    JsonDocument d;
    if (http("GET", "/api/v1/freqs", "", d) != 200) return false;
    std::lock_guard<std::mutex> l(mx);
    for (int k = 0; k < 3; k++) {
        S.freqs[k].clear();
        for (int f : d[kKeys[k]].as<JsonArrayConst>()) S.freqs[k].push_back(f);
    }
    return true;
}

void loadProfile(const std::string& tid) {
    JsonDocument d;
    bool ok = http("GET", "/api/v1/profiles?tid=" + (tid.empty() ? "global" : tid), "", d) == 200;
    JsonDocument g;
    bool gok = ok && !tid.empty() && http("GET", "/api/v1/profiles?tid=global", "", g) == 200;
    JsonDocument& from = tid.empty() ? d : g;
    std::lock_guard<std::mutex> l(mx);
    S.profileOk = ok;
    for (int m = 0; m < 4 && ok; m++)
        for (int k = 0; k < 3; k++) {
            S.profile[m][k] = d["profiles"][kModes[m]][kKeys[k]] | 0;
            if (tid.empty() || gok) S.global[m][k] = from["profiles"][kModes[m]][kKeys[k]] | 0;
        }
}

void loadCheats() {
    JsonDocument d;
    bool ok = http("GET", "/api/v1/cheats", "", d) == 200;
    std::lock_guard<std::mutex> l(mx);
    if (!ok) {
        nextCheats = nowMs() + 2000;  // ask again soon
        if (cheatsFor == S.live.tid) return;  // same game: keep the whole list we already have, the cursor stays put
    }
    cheatsFor = ok ? S.live.tid : "";
    S.cheatsOk = ok;
    S.cheats.clear();
    S.hasCheatBuild = !ok || d["tid"].isNull() || !d["bid"].isNull();
    if (!ok) return;
    for (JsonVariantConst c : d["cheats"].as<JsonArrayConst>()) {
        if (S.cheats.size() >= 120) break;
        S.cheats.push_back({c["id"] | 0, c["name"] | "?", c["enabled"] | false, c["master"] | false});
    }
}

void loadUv() {
    JsonDocument d;
    int code = http("GET", "/api/v1/uv", "", d);
    std::lock_guard<std::mutex> l(mx);
    if (code == 404) { S.uv = Uv(); S.uv.old = S.uv.known = true; return; }
    if (code != 200) return;  // keep what we have
    Uv u;
    u.known = true;
    u.reason = d["reason"] | "";
    auto read = [&](const char* name, std::vector<UvParam>& out) {
        for (JsonVariantConst p : d[name].as<JsonArrayConst>()) {
            out.push_back({p["key"] | "", p["value"] | 0, p["min"] | 0, p["max"] | 0, p["step"] | 1, p["max_step"] | 1, p["risk"] | 1,
                           !p["def"].isNull(), !p["orig"].isNull(), p["def"] | 0, p["orig"] | 0});
            for (JsonVariantConst v : p["values"].as<JsonArrayConst>()) out.back().values.push_back(v | 0);
            out.back().hasRec = !p["rec"].isNull();
            out.back().rec = p["rec"] | 0;
        }
    };
    read("params", u.params);
    read("ram", u.ram);
    u.trial = d["trial"]["state"] | "";
    for (JsonVariantConst c : d["trial"]["changes"].as<JsonArrayConst>()) u.changes.push_back({c["key"] | "", c["from"] | 0, c["to"] | 0});
    S.uv = u;
}

bool tryConnect(const std::string& ip) {
    { std::lock_guard<std::mutex> l(mx); S.ip = ip; }
    JsonDocument d;
    if (http("GET", "/api/v1/info", "", d) != 200 || d["swmon"].isNull()) return false;
    {
        std::lock_guard<std::mutex> l(mx);
        S.name = d["name"] | "Switch"; S.model = d["model"] | "?"; S.soc = d["soc"] | "?";
        S.fw = d["fw"] | "?"; S.ams = d["ams"] | "?"; S.swmon = d["swmon"] | "?";
        S.hoc = d["hoc"]["version"] | "?"; S.hocRunning = d["hoc"]["running"] | false;
        S.paired = d["paired"] | false;
        S.pair = S.paired ? Pair::Ok : Pair::None;
    }
    int fd = dial(ip);
    if (fd < 0) return false;
    std::string req = "GET /api/v1/live?hz=1 HTTP/1.1\r\nHost: " + ip +
                      "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      "Sec-WebSocket-Key: bnhjb2NrcGl0LWxpdmUxMg==\r\nSec-WebSocket-Version: 13\r\n\r\n";
    std::string head;
    char c;
    if (sendAll(fd, req))
        while (head.size() < 1024 && head.find("\r\n\r\n") == std::string::npos && waitFd(fd, false, 2000) && recv(fd, &c, 1, 0) == 1)
            head += c;
    if (head.compare(0, 12, "HTTP/1.1 101") != 0) { close(fd); return false; }
    ws = fd;
    wsBuf.clear();
    lastData = nowMs();
    freqsFor = ""; profileFor = "?";
    std::lock_guard<std::mutex> l(mx);
    S.conn = Conn::Online;
    return true;
}

void sendFrame(uint8_t op, const std::string& data) {  // client frames are masked (zero mask)
    if (data.size() > 125) return;
    std::string f;
    f += (char)(0x80 | op);
    f += (char)(0x80 | data.size());
    f.append(4, '\0');
    f += data;
    sendAll(ws, f);
}

void readLive() {
    if (!waitFd(ws, false, 100)) return;
    char buf[1024];
    int n = recv(ws, buf, sizeof buf, 0);
    if (n <= 0) { dropLive(); return; }
    wsBuf.append(buf, n);
    while (wsBuf.size() >= 2) {
        const uint8_t* p = (const uint8_t*)wsBuf.data();
        size_t len = p[1] & 0x7F, off = 2;
        if (len == 126) {
            if (wsBuf.size() < 4) return;
            len = (p[2] << 8) | p[3];
            off = 4;
        } else if (len == 127 || (p[1] & 0x80)) { dropLive(); return; }
        if (len > 8192) { dropLive(); return; }
        if (wsBuf.size() < off + len) return;
        int op = p[0] & 0x0F;
        if (op == 1) { parseState(wsBuf.data() + off, len); lastData = nowMs(); }
        else if (op == 9) sendFrame(0xA, wsBuf.substr(off, len));
        else if (op == 8) { dropLive(); return; }
        wsBuf.erase(0, off + len);
    }
}

void listenBeacon(int ms) {
    if (beacon < 0) {
        beacon = socket(AF_INET, SOCK_DGRAM, 0);
        if (beacon < 0) return;
        int one = 1;
        setsockopt(beacon, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a{};
        a.sin_family = AF_INET; a.sin_port = htons(SWMON_BEACON); a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(beacon, (sockaddr*)&a, sizeof a) < 0) { close(beacon); beacon = -1; return; }
    }
    if (!waitFd(beacon, false, ms)) return;
    char b[256];
    sockaddr_in from{};
    socklen_t fl = sizeof from;
    int n = recvfrom(beacon, b, sizeof b - 1, 0, (sockaddr*)&from, &fl);
    if (n <= 0) return;
    b[n] = 0;
    JsonDocument d;
    if (deserializeJson(d, b) || d["swmon"].isNull()) return;
    char ip[20];
    inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);  // the sender address, not the text in the packet
    beaconIp = ip;
}

// Simulator only: NX_SKIP=beacon,mdns,saved switches a discovery way off to test the next one.
bool skip(const char* way) {
#ifdef ARDUINO
    (void)way;
    return false;
#else
    const char* e = getenv("NX_SKIP");
    return e && strstr(e, way);
#endif
}

// Asks the network for switchmon.local. A query from a random port gets a direct (unicast) answer.
std::string askMdns() {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return "";
    static const uint8_t q[] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 9, 's', 'w', 'i', 't', 'c', 'h', 'm', 'o', 'n',
                                5, 'l', 'o', 'c', 'a', 'l', 0, 0, 1, 0x80, 1};
    sockaddr_in to{};
    to.sin_family = AF_INET; to.sin_port = htons(5353); to.sin_addr.s_addr = inet_addr("224.0.0.251");
    std::string ip;
    if (sendto(fd, q, sizeof q, 0, (sockaddr*)&to, sizeof to) == (int)sizeof q && waitFd(fd, false, 700)) {
        uint8_t r[256];
        sockaddr_in from{};
        socklen_t fl = sizeof from;
        int n = recvfrom(fd, r, sizeof r, 0, (sockaddr*)&from, &fl);
        if (n >= 12 && (r[2] & 0x80)) {
            char b[20];
            inet_ntop(AF_INET, &from.sin_addr, b, sizeof b);
            ip = b;
        }
    }
    close(fd);
    return ip;
}

// Last resort: knock on port 8765 of every address in the local /24, a few at a time.
std::vector<std::string> sweep(const std::string& mine) {
    std::vector<std::string> open;
    size_t dot = mine.rfind('.');
    if (dot == std::string::npos) return open;
    std::string net = mine.substr(0, dot + 1);
    constexpr int N = 8;
    for (int base = 1; base < 255 && open.empty(); base += N) {
        { std::lock_guard<std::mutex> l(mx); if (retarget || !netUp) break; }
        int fd[N];
        std::string ip[N];
        for (int i = 0; i < N; i++) {
            fd[i] = -1;
            if (base + i > 254) continue;
            ip[i] = net + std::to_string(base + i);
            sockaddr_in a{};
            a.sin_family = AF_INET; a.sin_port = htons(SWMON_PORT);
            if (ip[i] == mine || inet_pton(AF_INET, ip[i].c_str(), &a.sin_addr) != 1) continue;
            fd[i] = socket(AF_INET, SOCK_STREAM, 0);
            if (fd[i] < 0) continue;
            fcntl(fd[i], F_SETFL, fcntl(fd[i], F_GETFL, 0) | O_NONBLOCK);
            if (connect(fd[i], (sockaddr*)&a, sizeof a) < 0 && errno != EINPROGRESS) { close(fd[i]); fd[i] = -1; }
        }
        uint32_t end = nowMs() + 700;
        int left = 0;
        for (int i = 0; i < N; i++) left += fd[i] >= 0;
        while (left && (int32_t)(end - nowMs()) > 0) {
            fd_set w;
            FD_ZERO(&w);
            int top = -1;
            for (int i = 0; i < N; i++) if (fd[i] >= 0) { FD_SET(fd[i], &w); if (fd[i] > top) top = fd[i]; }
            timeval tv{0, 100000};
            if (select(top + 1, nullptr, &w, nullptr, &tv) <= 0) continue;
            for (int i = 0; i < N; i++) {
                if (fd[i] < 0 || !FD_ISSET(fd[i], &w)) continue;
                int e = 0;
                socklen_t len = sizeof e;
                if (getsockopt(fd[i], SOL_SOCKET, SO_ERROR, &e, &len) == 0 && !e) open.push_back(ip[i]);
                close(fd[i]);
                fd[i] = -1;
                left--;
            }
        }
        for (int i = 0; i < N; i++) if (fd[i] >= 0) close(fd[i]);
    }
    return open;
}

bool connectAs(const std::string& ip, const char* way) {
    if (!tryConnect(ip)) return false;
    misses = 0;
    std::lock_guard<std::mutex> l(mx);
    S.found = way;
    return true;
}

// One search round. A typed address is used alone; otherwise beacon, saved address, mDNS, then the sweep.
void search(const std::string& manual, const std::string& last, const std::string& mine) {
    if (!manual.empty()) { connectAs(manual, "manual"); return; }
    if (!beaconIp.empty() && !skip("beacon") && connectAs(beaconIp, "beacon")) return;
    beaconIp.clear();
    if (!last.empty() && !skip("saved") && connectAs(last, "saved")) return;
    if (!skip("mdns")) {
        std::string ip = askMdns();
        if (!ip.empty() && connectAs(ip, "mdns")) return;
    }
    if (++misses % 4 == 2)
        for (auto& ip : sweep(mine))
            if (connectAs(ip, "scan")) return;
}

void pairPoll() {
    if (pairId.empty() || (int32_t)(nowMs() - nextPair) < 0) return;
    nextPair = nowMs() + 1000;
    JsonDocument d;
    int code = http("GET", "/api/v1/pair/status?id=" + pairId, "", d);
    std::string st = d["state"] | "";
    std::lock_guard<std::mutex> l(mx);
    if (code == 200 && st == "approved") {
        S.token = d["token"] | "";
        S.paired = true; S.pair = Pair::Ok; S.notice = "ok:paired";
        pairId.clear();
    } else if (st == "expired" || code == 404 || (int32_t)(nowMs() - pairEnd) > 0) {
        S.pair = Pair::Failed;
        pairId.clear();
    }
}

void run() {
    for (;;) {
        std::function<void()> job;
        bool up, again, cheats, uv;
        std::string manual, last, mine;
        {
            std::lock_guard<std::mutex> l(mx);
            up = netUp; again = retarget; retarget = false; cheats = watchCheats; uv = watchUv;
            manual = manualIp; last = lastIp; mine = localIp;
            if (!jobs.empty()) { job = jobs.front(); jobs.pop_front(); }
        }
        if (again || !up) { if (ws >= 0) dropLive(); nextTry = 0; beaconIp.clear(); misses = 0; }
        if (!up) {
            { std::lock_guard<std::mutex> l(mx); S.conn = Conn::Offline; }
            usleep(100000);
            continue;
        }
        if (ws < 0) {
            { std::lock_guard<std::mutex> l(mx); S.conn = Conn::Searching; }
            listenBeacon(300);
            if (beacon < 0) usleep(300000);
            if ((int32_t)(nowMs() - nextTry) >= 0) {
                search(manual, last, mine);
                if (ws < 0) nextTry = nowMs() + 3000;
            }
            if (ws < 0) { if (job) notice("no_answer"); continue; }
        }
        if (job) job();
        if (ws < 0) continue;
        readLive();
        if (ws >= 0 && nowMs() - lastData > 6000) dropLive();
        if (ws < 0) continue;
        pairPoll();
        std::string mode, tid;
        uint32_t seq;
        { std::lock_guard<std::mutex> l(mx); mode = S.live.mode; tid = S.live.tid; seq = S.seq; }
        if (!seq) continue;
        if (mode != freqsFor && (int32_t)(nowMs() - nextFreqs) >= 0) {
            if (loadFreqs()) freqsFor = mode;
            else nextFreqs = nowMs() + 2000;  // ask again, else the keys stay dead until the mode changes
        }
        if (tid != profileFor || (int32_t)(nowMs() - nextProfile) >= 0) { profileFor = tid; nextProfile = nowMs() + 15000; loadProfile(tid); }
        if (uv && (int32_t)(nowMs() - nextUv) >= 0) { nextUv = nowMs() + 3000; loadUv(); }
        if (cheats && (int32_t)(nowMs() - nextCheats) >= 0) { nextCheats = nowMs() + 10000; loadCheats(); }
    }
}

void post(std::function<void()> f) {
    std::lock_guard<std::mutex> l(mx);
    if (jobs.size() < 8) jobs.push_back(std::move(f));
}
}  // namespace

void linkStart() {
#ifdef ARDUINO
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    cfg.stack_size = 12288;
    esp_pthread_set_cfg(&cfg);
#endif
    std::thread(run).detach();
}
void linkNetwork(bool up, const std::string& ip) { std::lock_guard<std::mutex> l(mx); netUp = up; localIp = ip; }
void linkTarget(const std::string& manual, const std::string& last) {
    std::lock_guard<std::mutex> l(mx);
    manualIp = manual; lastIp = last; retarget = true;
}
void linkToken(const std::string& t) { std::lock_guard<std::mutex> l(mx); S.token = t; }
Shared linkGet() { std::lock_guard<std::mutex> l(mx); return S; }
std::string linkTakeNotice() { std::lock_guard<std::mutex> l(mx); std::string n = S.notice; S.notice.clear(); return n; }

void linkPair(const std::string& client) {
    { std::lock_guard<std::mutex> l(mx); S.pair = Pair::Waiting; S.combo.clear(); }
    post([client] {
        JsonDocument d, b;
        b["client"] = client;
        std::string body;
        serializeJson(b, body);
        int code = http("POST", "/api/v1/pair/start", body, d);
        std::lock_guard<std::mutex> l(mx);
        if (code != 200) { S.pair = Pair::Failed; return; }
        pairId = d["pair_id"] | "";
        S.combo = d["combo"] | "ZL+ZR+Minus";
        pairEnd = nowMs() + (d["expires_s"] | 60) * 1000;
        nextPair = nowMs() + 1000;
    });
}
void linkUnpair() {
    post([] {
        JsonDocument d;
        http("DELETE", "/api/v1/pair", "", d);
        std::lock_guard<std::mutex> l(mx);
        S.token.clear(); S.paired = false; S.pair = Pair::None; S.notice = "ok:unpaired";
    });
}
static std::string one(int module, int mhz) { return std::string("\"") + kKeys[module] + "\":" + std::to_string(mhz); }
void linkOverride(int m, int mhz) {
    post([m, mhz] { change("POST", "/api/v1/clock/override", "{" + one(m, mhz) + "}", mhz ? "ok:applied" : "ok:reset"); });
}
void linkOverrideClear(const char* notice) {
    post([notice] { change("POST", "/api/v1/clock/override", "{\"cpu_mhz\":0,\"gpu_mhz\":0,\"ram_mhz\":0}", notice); });
}
void linkGovernor(int unit, bool on) {
    std::string body = std::string("{\"") + (unit == 0 ? "cpu" : "gpu") + "\":" + (on ? "true" : "false") + "}";
    post([body, on] { change("POST", "/api/v1/governor", body, on ? "ok:gov_on" : "ok:gov_off"); });
}
void linkGovernorReset() { post([] { change("POST", "/api/v1/governor", "{\"reset\":true}", nullptr); }); }
void linkGovernorKeep(int unit, bool on) {
    std::string body = std::string("{\"") + (unit == 0 ? "cpu" : "gpu") + "\":" + (on ? "true" : "false") + "}";
    post([body] { change("POST", "/api/v1/governor", body, nullptr); });
}
void linkUnlock(bool on) {
    post([on] { change("POST", "/api/v1/unlock", on ? "{\"enabled\":true}" : "{\"enabled\":false}", on ? "ok:unlockon" : "ok:unlockoff"); });
}
void linkAutostart(bool on) {
    post([on] { change("POST", "/api/v1/autostart", on ? "{\"enabled\":true}" : "{\"enabled\":false}", on ? "ok:autoon" : "ok:autooff"); });
}
void linkPower(bool reboot) {
    post([reboot] { change("POST", "/api/v1/power", reboot ? "{\"reboot\":true}" : "{\"reboot\":false}", reboot ? "ok:reboot" : "ok:off"); });
}
void linkUsb30(bool on) {
    post([on] { change("POST", "/api/v1/usb30", on ? "{\"enabled\":true}" : "{\"enabled\":false}", "ok:usb30"); });
}
void linkSaveProfile(int m, int mhz, const std::string& tid, const std::string& mode) {
    post([=] {
        if (change("PUT", "/api/v1/profiles?tid=" + (tid.empty() ? std::string("global") : tid),
                   "{\"mode\":\"" + mode + "\"," + one(m, mhz) + "}", "ok:saved"))
            loadProfile(tid);
    });
}
void linkSnapshot() { post([] { change("POST", "/api/v1/snapshot", "", "ok:snapshot"); }); }
void linkWatchCheats(bool on) {
    std::lock_guard<std::mutex> l(mx);
    if (on && !watchCheats) nextCheats = 0;
    watchCheats = on;
}
void linkWatchUv(bool on) {
    std::lock_guard<std::mutex> l(mx);
    if (on && !watchUv) { nextUv = 0; S.uv = Uv(); }
    watchUv = on;
}
static void uvPost(const std::string& what, const std::string& body, const char* ok) {
    post([=] {
        change("POST", "/api/v1/uv/" + what, body, ok);
        loadUv();
    });
}
void linkUvTry(const std::vector<UvChange>& changes) {
    std::string body = "{";
    for (const UvChange& c : changes) body += (body.size() > 1 ? "," : "") + std::string("\"") + c.key + "\":" + std::to_string(c.to);
    uvPost("try", body + "}", "ok:uv_try");
}
void linkUvKeep() { uvPost("keep", "", "ok:uv_keep"); }
void linkUvCancel() { uvPost("cancel", "", "ok:uv_cancel"); }
void linkSetCheat(int id, bool on) {
    post([id, on] {
        if (change("PUT", "/api/v1/cheats/" + std::to_string(id), on ? "{\"enabled\":true}" : "{\"enabled\":false}", nullptr)) loadCheats();
    });
}
