// swmon network loop: HTTP + WebSocket on 8765, mDNS responder, UDP beacon.
// One thread, poll() based, works the same with libnx BSD sockets and on a computer.
#include "server.hpp"
#include "core.hpp"
#include "json.hpp"
#include "mdns.hpp"
#include "sha1.hpp"
#include "store.hpp"
#include "unlock.hpp"
#include "uv.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

const char* const kModeNames[MODE_COUNT] = {"handheld", "charging_usb", "charging_official", "docked"};
static const char* kModKeys[MOD_COUNT] = {"cpu_mhz", "gpu_mhz", "ram_mhz"};

static const size_t kMaxConns = 8;
static const size_t kMaxLive = 4;
static const size_t kMaxRequest = 8192;

namespace {

struct Conn {
    int fd = -1;
    std::string in, out;
    bool ws = false, closeAfterWrite = false;
    uint32_t peer = 0;  // client IPv4 address
    float hz = 1;
    uint64_t nextSend = 0, lastActive = 0;
};

Conn g_conns[kMaxConns];
int g_listen = -1, g_beacon = -1;
Mdns g_mdns;
Pairing g_pair;
Info g_info;
Hw g_hw;
bool g_hwOk = false;
State g_state;
int g_powerAsked = -1;  // 1 restart, 0 power off, asked over the network and not yet started
uint64_t g_powerAt = 0;
uint64_t g_stateAt = 0;
volatile bool* g_running = nullptr;

void setNonBlock(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

// ---------------------------------------------------------------- JSON builders
std::string ipStr(uint32_t ip) {
    char b[20]; uint8_t* p = (uint8_t*)&ip;
    snprintf(b, sizeof b, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
    return b;
}

std::string infoJson(bool paired) {
    JsonW j; j.obj();
    j.kv("swmon", SWMON_VERSION).kvi("api", SWMON_API)
     .kv("name", g_info.name).kv("model", g_info.model).kv("soc", g_info.soc)
     .kv("fw", g_info.fw).kv("ams", g_info.ams);
    j.key("hoc").obj().kvb("running", g_info.hocRunning).kv("version", g_info.hocVersion)
     .kvi("api", g_info.hocApi).kvb("kip_loaded", g_info.kipLoaded).kvi("kip_version", g_info.kipVersion).end();
    uint32_t ip = platIpv4();
    j.key("ip"); if (ip) j.str(ipStr(ip)); else j.null();
    j.kvb("paired", paired).end();
    return j.s;
}

std::string hwJson() {
    JsonW j; j.obj();
    j.key("speedo").obj().kviOrNull("cpu", g_hw.speedo[0], g_hwOk).kviOrNull("gpu", g_hw.speedo[1], g_hwOk).kviOrNull("soc", g_hw.speedo[2], g_hwOk).end();
    j.key("iddq").obj().kviOrNull("cpu", g_hw.iddq[0], g_hwOk).kviOrNull("gpu", g_hw.iddq[1], g_hwOk).kviOrNull("soc", g_hw.iddq[2], g_hwOk).end();
    j.key("dram").obj().kviOrNull("id", g_hw.dramId, g_hwOk && g_hw.dramId >= 0).kviOrNull("gb", g_hw.dram8gb ? 8 : 4, g_hwOk).end();
    j.key("wafer").obj().kviOrNull("x", g_hw.waferX, g_hwOk).kviOrNull("y", g_hw.waferY, g_hwOk).end();
    j.end();
    return j.s;
}

void modJson(JsonW& j, const char* k, const ModState& m, bool withMv) {
    j.key(k).obj().kvi("mhz", m.mhz).kvi("target_mhz", m.targetMhz).kvi("override_mhz", m.overrideMhz)
     .kvfOrNull("load_pct", m.loadPct, m.loadPct >= 0);
    if (withMv) j.kviOrNull("mv", m.mv, m.mv >= 0);
}

std::string deviceJson(const std::vector<DevSection>& list) {
    JsonW j; j.obj().key("sections").arr();
    for (const DevSection& d : list) {
        if (d.rows.empty()) continue;
        j.obj().kv("id", d.id);
        if (d.player >= 0) j.kvi("player", d.player).kv("type", d.type);
        j.key("rows").obj();
        for (const auto& r : d.rows) j.kv(r.first.c_str(), r.second);
        j.end().end();
    }
    j.endArr().end();
    return j.s;
}

std::string stateJson(const State& s) {
    JsonW j; j.obj();
    j.key("t").unum(s.tMs).kv("mode", s.mode);
    j.key("app"); if (s.appTid) { j.obj().key("tid").hex16(s.appTid).end(); } else j.null();
    modJson(j, "cpu", s.mod[MOD_CPU], true); j.end();
    modJson(j, "gpu", s.mod[MOD_GPU], true); j.end();
    modJson(j, "ram", s.mod[MOD_RAM], false);
    j.kviOrNull("used_mb", s.ramUsedMb, s.ramUsedMb >= 0).kviOrNull("total_mb", s.ramTotalMb, s.ramTotalMb > 0)
     .kviOrNull("vdd2_mv", s.vdd2Mv, s.vdd2Mv >= 0).kviOrNull("vddq_mv", s.vddqMv, s.vddqMv >= 0).end();
    j.kviOrNull("soc_mv", s.socMv, s.socMv >= 0);
    j.key("temp").obj()
     .kvfOrNull("soc_c", s.tSoc, s.tSoc > -100).kvfOrNull("pcb_c", s.tPcb, s.tPcb > -100)
     .kvfOrNull("skin_c", s.tSkin, s.tSkin > -100).kvfOrNull("battery_c", s.tBat, s.tBat > -100)
     .kvfOrNull("cpu_c", s.tCpu, s.tCpu > -100).kvfOrNull("gpu_c", s.tGpu, s.tGpu > -100)
     .kvfOrNull("dram_c", s.tDram, s.tDram > -100).end();
    j.kviOrNull("fan_pct", s.fanPct, s.fanPct >= 0);
    j.key("power").obj().kviOrNull("now_mw", s.powerNowMw, s.hasPower).kviOrNull("avg_mw", s.powerAvgMw, s.hasPower)
     .kvfOrNull("battery_pct", s.batteryPct, s.batteryPct >= 0).kviOrNull("battery_mv", s.batteryMv, s.batteryMv >= 0).end();
    j.kviOrNull("fps", s.fps, s.fps >= 0);
    j.key("pads").arr();
    for (const Pad& p : s.pads) {
        j.obj().kvi("player", p.player).kv("type", p.type)
         .kv("conn", p.conn == 1 ? "bluetooth" : p.conn == 2 ? "rail" : p.conn == 3 ? "usb" : "unknown")
         .kviOrNull("battery", p.battery, p.battery >= 0).kvb("charging", p.charging).end();
    }
    j.endArr();
    j.key("charger"); if (s.charger >= 0) j.str(s.charger == 0 ? "none" : s.charger == 1 ? "enough" : s.charger == 2 ? "low" : "unsupported"); else j.null();
    j.key("net"); if (s.netType > 0) j.obj().kv("type", s.netType == 2 ? "ethernet" : "wifi").kviOrNull("wifi_bars", s.wifiBars, s.netType == 1 && s.wifiBars >= 0).end(); else j.null();
    j.key("display").obj().kviOrNull("render_height", s.renderHeight, s.renderHeight > 0).kviOrNull("refresh_hz", s.refreshHz, s.refreshHz > 0).end();
    j.key("usb30"); if (s.usb30 >= 0 || s.usb30Saved >= 0) { j.obj(); j.key("running"); if (s.usb30 >= 0) j.boolean(s.usb30 == 1); else j.null(); j.key("saved"); if (s.usb30Saved >= 0) j.boolean(s.usb30Saved == 1); else j.null(); j.end(); } else j.null();
    j.key("autostart"); if (s.autostart >= 0) j.boolean(s.autostart == 1); else j.null();
    j.key("unlock").boolean(unlock::enabled());
    j.key("governor"); if (s.gov[0] >= 0) j.obj().kvb("cpu", s.gov[0] != 0).kvb("gpu", s.gov[1] != 0).end(); else j.null();
    j.key("uv_trial"); if (const char* t = uv::trialState()) j.str(t); else j.null();
    j.key("hoc").obj().kv("profile", s.mode).kvb("reboot_required", s.rebootRequired).end();
    j.end();
    return j.s;
}

std::string profileJson(uint64_t tid, const Profile& p) {
    JsonW j; j.obj();
    j.key("tid"); if (tid) j.hex16(tid); else j.str("global");
    j.key("profiles").obj();
    for (int m = 0; m < MODE_COUNT; m++) {
        j.key(kModeNames[m]).obj();
        for (int k = 0; k < MOD_COUNT; k++) j.kvi(kModKeys[k], p.mhz[m][k]);
        j.end();
    }
    j.end().end();
    return j.s;
}

const State& freshState() {
    uint64_t now = platMonoMs();
    if (now - g_stateAt >= 200 || !g_stateAt) {  // never read the console more than 5x/s
        platState(g_state);
        g_stateAt = now;
    }
    return g_state;
}

// ---------------------------------------------------------------- HTTP
const char* kCors =
    "Access-Control-Allow-Origin: *\r\n"
    "Access-Control-Allow-Headers: Authorization, Content-Type\r\n"
    "Access-Control-Allow-Methods: GET, POST, PUT, DELETE, OPTIONS\r\n"
    "Access-Control-Allow-Private-Network: true\r\n";

std::string reply(int code, const std::string& body) {
    const char* reason = code == 200 ? "OK" : code == 204 ? "No Content" : code == 400 ? "Bad Request" :
                         code == 401 ? "Unauthorized" : code == 404 ? "Not Found" : code == 409 ? "Conflict" :
                         code == 503 ? "Service Unavailable" : "Internal Server Error";
    char h[512];
    snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\n%sContent-Type: application/json; charset=utf-8\r\n"
             "Content-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
             code, reason, kCors, body.size());
    return h + body;
}

std::string error(int code, const char* e, const std::string& msg) {
    JsonW j; j.obj().kv("error", e).kv("msg", msg).end();
    return reply(code, j.s);
}

std::string qparam(const std::string& query, const char* name) {
    std::string pat = std::string(name) + "=";
    size_t p = 0;
    while (p < query.size()) {
        size_t e = query.find('&', p);
        if (e == std::string::npos) e = query.size();
        if (query.compare(p, pat.size(), pat) == 0) return query.substr(p + pat.size(), e - p - pat.size());
        p = e + 1;
    }
    return "";
}

bool parseTid(const std::string& s, uint64_t& out) {
    if (s == "global" || s.empty()) { out = 0; return s == "global"; }
    if (s.size() != 16) return false;
    char* e; out = strtoull(s.c_str(), &e, 16);
    return *e == 0;
}

// Safety limits. Above them swmon refuses.
uint32_t limitMhz(Module m, Mode mode) {
    bool dock = mode == MODE_DOCKED;
    bool mariko = g_info.soc == "mariko", lite = g_info.model == "lite";
    if (m == MOD_RAM) return 0;  // RAM is limited by the frequency list only
    if (mariko) {
        if (dock) return m == MOD_CPU ? 2499 : 1267;
        if (lite) return m == MOD_CPU ? 1963 : 998;
        return m == MOD_CPU ? 2091 : 1075;
    }
    if (dock) return m == MOD_CPU ? 2091 : 998;
    return m == MOD_CPU ? 1785 : 614;
}

// Checks the values in the body. Fills want[] (UINT32_MAX = field absent).
const std::vector<uint32_t>& gridMhz(Module m) {  // standard Horizon OC clock steps
    static const std::vector<uint32_t> mar[MOD_COUNT] = {
        {612, 714, 816, 918, 1020, 1122, 1224, 1326, 1428, 1581, 1683, 1785, 1887, 1963, 2091, 2193, 2295, 2397, 2499, 2601, 2703, 2805},
        {76, 153, 230, 307, 384, 460, 537, 614, 691, 768, 844, 921, 998, 1075, 1152, 1228, 1267, 1305, 1344, 1382, 1420, 1459, 1497, 1536},
        {1331, 1600, 1866, 1996, 2133, 2400, 2666, 2933, 3200}};
    static const std::vector<uint32_t> eri[MOD_COUNT] = {
        {612, 714, 816, 918, 1020, 1122, 1224, 1326, 1428, 1581, 1683, 1785, 1887, 1963, 2091, 2193, 2295},
        {76, 153, 230, 307, 384, 460, 537, 614, 691, 768, 844, 921, 998},
        {1331, 1600, 1862, 1996, 2131}};
    return g_info.soc == "erista" ? eri[m] : mar[m];
}

std::string checkFreqs(const std::string& body, Mode mode, uint32_t want[MOD_COUNT], bool forOverride) {
    for (int k = 0; k < MOD_COUNT; k++) {
        want[k] = UINT32_MAX;
        int64_t v;
        if (!jsonInt(body, kModKeys[k], v)) {
            if (jsonFind(body, kModKeys[k])) return error(400, "bad_request", std::string(kModKeys[k]) + " must be a whole number");
            continue;
        }
        if (v == 0) { want[k] = 0; continue; }
        std::vector<uint32_t> list;
        if (!platFreqs((Module)k, list)) return error(503, "hoc_unavailable", "Horizon OC did not return the frequency list");
        bool found = false;
        for (uint32_t f : list) if ((int64_t)f == v) found = true;
        // Horizon OC lists only the clocks allowed in the current mode (no GPU 1228 on battery),
        // so for a profile of another mode also accept the standard clock grid.
        if (!found && !forOverride) for (uint32_t f : gridMhz((Module)k)) if ((int64_t)f == v) found = true;
        if (!found) return error(409, "not_in_freq_list", std::string(kModKeys[k]) + "=" + std::to_string(v) + " is not in /api/v1/freqs");
        uint32_t lim = limitMhz((Module)k, mode);
        if (lim && v > lim)
            return error(409, "over_limit", std::string(kModKeys[k]) + "=" + std::to_string(v) + " is above " + std::to_string(lim) + " for " + kModeNames[mode]);
        want[k] = (uint32_t)v;
    }
    return "";
}

Mode currentMode() {
    const State& s = freshState();
    for (int m = 0; m < MODE_COUNT; m++) if (s.mode == kModeNames[m]) return (Mode)m;
    return MODE_HANDHELD;  // "charging" marker: use the strictest limits
}

std::string handle(const std::string& method, const std::string& path, const std::string& query,
                   const std::string& auth, const std::string& body, const std::string& origin, uint32_t peer) {
    bool authed = auth.size() > 7 && auth.compare(0, 7, "Bearer ") == 0 && g_pair.valid(auth.substr(7));
    if (method == "OPTIONS") return reply(204, "");

    if (method == "GET") {
        if (path == "/api/v1/info") return reply(200, infoJson(authed));
        if (path == "/api/v1/hw") { if (!g_hwOk) g_hwOk = platHw(g_hw); return reply(200, hwJson()); }
        if (path == "/api/v1/device") {  // serial numbers: unlike other reads, only for a paired client
            if (!authed) return error(401, "unauthorized", "pair first: POST /api/v1/pair/start");
            return reply(200, deviceJson(platDevice(freshState().mode == "docked")));
        }
        if (path == "/api/v1/state") return reply(200, stateJson(freshState()));
        if (path == "/api/v1/freqs") {
            JsonW j; j.obj();
            for (int k = 0; k < MOD_COUNT; k++) {
                std::vector<uint32_t> l;
                j.key(kModKeys[k]);
                if (!platFreqs((Module)k, l)) { j.null(); continue; }
                j.arr(); for (auto f : l) j.unum(f); j.endArr();
            }
            return reply(200, j.end().s);
        }
        if (path == "/api/v1/profiles") {
            uint64_t tid;
            if (!parseTid(qparam(query, "tid"), tid)) return error(400, "bad_request", "tid must be 16 hex digits or 'global'");
            Profile p;
            if (!platGetProfile(tid, p)) return error(503, "hoc_unavailable", "Horizon OC did not answer");
            return reply(200, profileJson(tid, p));
        }
        if (path == "/api/v1/pair/status") {
            const Pairing::Pending* p = g_pair.find(qparam(query, "id"), peer);
            if (!p) return error(404, "not_found", "unknown pair_id");
            JsonW j; j.obj();
            if (p->approved) j.kv("state", "approved").kv("token", p->token);
            // "expired" makes every client, old ones too, stop and offer to try again
            else if (p->contested) j.kv("state", "expired").kv("reason", "conflict");
            else if (platMonoMs() - p->startMs > 60000) j.kv("state", "expired");
            else j.kv("state", "pending");
            return reply(200, j.end().s);
        }
        if (path == "/api/v1/cheats") {
            CheatList l;
            std::string err;
            if (platCheats(freshState().appTid, l, err) != CHEAT_OK) return error(503, "cht_unavailable", err);
            JsonW j; j.obj();
            j.key("tid"); if (l.tid) j.hex16(l.tid); else j.null();
            if (l.tid) { j.key("bid"); if (l.hasBid) j.hex16(l.bid); else j.null(); j.key("version").null(); }
            j.key("cheats").arr();
            for (auto& c : l.cheats)
                j.obj().key("id").unum(c.id).kv("name", c.name).kvb("enabled", c.enabled).kvb("master", c.master).end();
            return reply(200, j.endArr().end().s);
        }
        if (path == "/api/v1/uv") {
            JsonW j;
            uv::json(j, freshState().autostart);
            return reply(200, j.s);
        }
        if (path == "/api/v1/snapshot") {
            JsonW j; j.obj().key("snapshots").arr();
            for (auto& d : listDir("/config/swmon/golden")) j.str("/config/swmon/golden/" + d);
            return reply(200, j.endArr().end().s);
        }
    }
    if (method == "POST" && path == "/api/v1/pair/start") {
        if (!body.empty() && !jsonValid(body)) return error(400, "bad_request", "body is not valid JSON");
        std::string name = "unknown";
        jsonStr(body, "client", name, 64);
        std::string id = g_pair.start(name, ipStr(peer) + " " + origin, peer);
        JsonW j; j.obj().kv("pair_id", id).kv("method", "buttons").kv("combo", "ZL+ZR+Minus").kvi("expires_s", 60).end();
        return reply(200, j.s);
    }

    // ---- everything below needs a token
    if (!authed) {
        bool known = path == "/api/v1/pair/clients" || path == "/api/v1/pair" || path == "/api/v1/clock/override" ||
                     path == "/api/v1/profiles" || path == "/api/v1/snapshot" || path == "/api/v1/governor" || path == "/api/v1/usb30" || path == "/api/v1/autostart" || path == "/api/v1/power" || path == "/api/v1/unlock" || path.compare(0, 10, "/api/v1/uv") == 0 ||
                     path.compare(0, 15, "/api/v1/cheats/") == 0;
        return known ? error(401, "unauthorized", "pair first: POST /api/v1/pair/start")
                     : error(404, "not_found", path);
    }
    // some commands take no body; a body that is there must be whole, correct JSON
    if ((method == "POST" || method == "PUT") && !body.empty() && !jsonValid(body))
        return error(400, "bad_request", "body is not valid JSON");
    if (method == "GET" && path == "/api/v1/pair/clients") {
        JsonW j; j.obj().key("clients").arr();
        for (auto& c : g_pair.clients())
            j.obj().kv("name", c.name).key("added").unum(c.addedMs).kvb("self", c.token == auth.substr(7)).end();
        return reply(200, j.endArr().end().s);
    }
    if (method == "DELETE" && path == "/api/v1/pair") {
        g_pair.remove(auth.substr(7));
        return reply(200, "{\"ok\":true}");
    }
    if (method == "POST" && path == "/api/v1/clock/override") {
        uint32_t want[MOD_COUNT];
        std::string e = checkFreqs(body, currentMode(), want, true);
        if (!e.empty()) return e;
        for (int k = 0; k < MOD_COUNT; k++)
            if (want[k] != UINT32_MAX && !platOverride((Module)k, want[k]))
                return error(503, "hoc_unavailable", "Horizon OC refused the override");
        platLog("override cpu=%d gpu=%d ram=%d (-1 = unchanged)", (int)want[0], (int)want[1], (int)want[2]);
        g_stateAt = 0;
        return reply(200, "{\"ok\":true}");
    }
    if (method == "POST" && path == "/api/v1/governor") {
        bool cpu = false, gpu = false, reset = false;
        bool hasCpu = jsonBool(body, "cpu", cpu), hasGpu = jsonBool(body, "gpu", gpu);
        jsonBool(body, "reset", reset);
        if ((!hasCpu && jsonFind(body, "cpu")) || (!hasGpu && jsonFind(body, "gpu")))
            return error(400, "bad_request", "cpu and gpu must be true or false");
        if (!hasCpu && !hasGpu && !reset) return error(400, "bad_request", "need cpu, gpu or reset");
        if (!platGovernor(reset ? -1 : hasCpu ? cpu : -2, reset ? -1 : hasGpu ? gpu : -2))
            return error(503, "hoc_unavailable", "Horizon OC refused the governor change");
        platLog("governor cpu=%d gpu=%d reset=%d", hasCpu ? cpu : -1, hasGpu ? gpu : -1, reset);
        g_stateAt = 0;
        return reply(200, "{\"ok\":true}");
    }
    if (method == "POST" && path == "/api/v1/usb30") {
        bool on = false;
        if (!jsonBool(body, "enabled", on)) return error(400, "bad_request", "need enabled");
        if (!platUsb30(on)) return error(500, "internal", "could not write system_settings.ini");
        platLog("usb30_force_enabled saved as %d, applies after reboot", on);
        g_stateAt = 0;
        return reply(200, "{\"ok\":true}");
    }
    if (method == "POST" && (path == "/api/v1/uv/try" || path == "/api/v1/uv/keep" || path == "/api/v1/uv/cancel")) {
        std::string msg;
        std::string code = path == "/api/v1/uv/try" ? uv::tryValues(body, freshState().autostart, msg)
                           : path == "/api/v1/uv/keep" ? uv::keep(msg) : uv::cancel(msg);
        std::string who = "?";
        for (auto& c : g_pair.clients()) if (c.token == auth.substr(7)) who = c.name;
        platLog("uv: %s asked by '%s': %s", path.c_str() + 11, who.c_str(), code.empty() ? "done" : code.c_str());
        g_stateAt = 0;
        if (!code.empty()) return error(code == "internal" ? 500 : code == "bad_request" ? 400 : 409, code.c_str(), msg);
        return reply(200, path == "/api/v1/uv/try" ? "{\"ok\":true,\"reboot_required\":true}" : "{\"ok\":true}");
    }
    if (method == "POST" && path == "/api/v1/power") {
        bool reboot = false;
        if (!jsonBool(body, "reboot", reboot)) return error(400, "bad_request", "need reboot (true or false)");
        g_powerAsked = reboot ? 1 : 0;
        g_powerAt = platMonoMs() + 700;  // the answer leaves first
        platLog("%s asked by a paired client", reboot ? "restart" : "power off");
        return reply(200, "{\"ok\":true}");
    }
    if (method == "POST" && path == "/api/v1/autostart") {
        bool on = false;
        if (!jsonBool(body, "enabled", on)) return error(400, "bad_request", "need enabled");
        if (!platAutostart(on)) return error(500, "internal", "could not change boot2.flag");
        platLog("autostart %s", on ? "on" : "off");
        g_stateAt = 0;
        return reply(200, "{\"ok\":true}");
    }
    if (method == "POST" && path == "/api/v1/unlock") {
        bool on = false;
        if (!jsonBool(body, "enabled", on)) return error(400, "bad_request", "need enabled");
        if (!unlock::setEnabled(on)) return error(500, "internal", "could not save the switch");
        platLog("unlock after start %s", on ? "on" : "off");
        g_stateAt = 0;
        return reply(200, "{\"ok\":true}");
    }
    if (method == "PUT" && path == "/api/v1/profiles") {
        uint64_t tid;
        if (!parseTid(qparam(query, "tid"), tid)) return error(400, "bad_request", "tid must be 16 hex digits or 'global'");
        std::string modeName;
        int mode = -1;
        if (jsonStr(body, "mode", modeName))
            for (int m = 0; m < MODE_COUNT; m++) if (modeName == kModeNames[m]) mode = m;
        if (mode < 0) return error(400, "bad_request", "mode must be handheld, charging_usb, charging_official or docked");
        uint32_t want[MOD_COUNT];
        std::string e = checkFreqs(body, (Mode)mode, want, false);
        if (!e.empty()) return e;
        Profile p;
        if (!platGetProfile(tid, p)) return error(503, "hoc_unavailable", "Horizon OC did not answer");
        // backup of the old profile before any change
        std::string tidStr = tid ? std::string(profileJson(tid, p), 8, 16) : "global";
        std::string bk = "/config/swmon/backup/profile-" + tidStr + "-" + stamp(platNowMs()) + ".json";
        if (!mkdirs("/config/swmon/backup") || !writeFile(bk, profileJson(tid, p)))
            return error(500, "internal", "could not write the backup, nothing changed");
        for (int k = 0; k < MOD_COUNT; k++) if (want[k] != UINT32_MAX) p.mhz[mode][k] = want[k];
        if (!platSetProfile(tid, p)) return error(503, "hoc_unavailable", "Horizon OC refused the profile");
        platLog("profile %s %s cpu=%u gpu=%u ram=%u", tidStr.c_str(), kModeNames[mode], p.mhz[mode][0], p.mhz[mode][1], p.mhz[mode][2]);
        JsonW j; j.obj().kvb("ok", true).kv("backup", bk).end();
        return reply(200, j.s);
    }
    if (method == "PUT" && path.compare(0, 15, "/api/v1/cheats/") == 0) {
        std::string ids = path.substr(15);
        if (ids.empty() || ids.size() > 9 || ids.find_first_not_of("0123456789") != std::string::npos)
            return error(404, "not_found", "unknown cheat id");
        uint32_t id = (uint32_t)strtoul(ids.c_str(), nullptr, 10);
        bool want;
        if (!jsonBool(body, "enabled", want)) return error(400, "bad_request", "body must be {\"enabled\":true|false}");
        std::string err;
        switch (platCheatSet(freshState().appTid, id, want, err)) {
            case CHEAT_OK: break;
            case CHEAT_NOT_FOUND: return error(404, "not_found", err);
            case CHEAT_MASTER: return error(409, "master_cheat", "the master cheat cannot be switched");
            default: return error(503, "cht_unavailable", err);
        }
        platLog("cheat %u -> %s", id, want ? "on" : "off");
        JsonW j; j.obj().kvb("ok", true).key("id").unum(id).kvb("enabled", want).end();
        return reply(200, j.s);
    }
    if (method == "POST" && path == "/api/v1/snapshot") {
        std::string dir = "/config/swmon/golden/" + stamp(platNowMs());
        if (!mkdirs(dir)) return error(500, "internal", "could not create " + dir);
        static const char* files[][2] = {
            {"/config/horizon-oc/config.ini", "/config.ini"},
            {"/atmosphere/kips/hoc.kip", "/hoc.kip"},
            {"/bootloader/hekate_ipl.ini", "/hekate_ipl.ini"},
        };
        JsonW j; j.obj().kvb("ok", true).kv("path", dir).key("files").arr();
        for (auto& f : files)
            if (fileExists(f[0]) && copyFile(f[0], dir + f[1])) j.str(f[0]);
        return reply(200, j.endArr().end().s);
    }
    return error(404, "not_found", path);
}

// ---------------------------------------------------------------- WebSocket
void wsSend(Conn& c, const std::string& text) {
    std::string h;
    h += (char)0x81;
    size_t n = text.size();
    if (n < 126) h += (char)n;
    else { h += (char)126; h += (char)(n >> 8); h += (char)(n & 0xff); }
    c.out += h + text;
}

// returns false when the connection must close
bool wsReceive(Conn& c) {
    while (c.in.size() >= 2) {
        uint8_t b1 = c.in[0], b2 = c.in[1];
        size_t n = b2 & 0x7f, off = 2;
        if (n == 126) { if (c.in.size() < 4) return true; n = (uint8_t)c.in[2] << 8 | (uint8_t)c.in[3]; off = 4; }
        else if (n == 127) return false;  // we never accept huge frames
        bool masked = b2 & 0x80;
        if (c.in.size() < off + (masked ? 4 : 0) + n) return true;
        std::string data = c.in.substr(off + (masked ? 4 : 0), n);
        if (masked) for (size_t i = 0; i < n; i++) data[i] ^= c.in[off + (i & 3)];
        c.in.erase(0, off + (masked ? 4 : 0) + n);
        int op = b1 & 0x0f;
        if (op == 0x8) return false;
        if (op == 0x9 && n < 126) { c.out += (char)0x8A; c.out += (char)n; c.out += data; }
        if (op == 0x1) {
            int64_t hz;
            if (jsonInt(data, "hz", hz)) c.hz = hz < 1 ? 1 : hz > 4 ? 4 : (float)hz;
            const char* v = jsonFind(data, "hz");
            if (v) { float f = strtof(v, nullptr); if (f >= 0.2f && f <= 4) c.hz = f; }
        }
    }
    return true;
}

size_t liveCount() {
    size_t n = 0;
    for (auto& c : g_conns) if (c.fd >= 0 && c.ws) n++;
    return n;
}

// ---------------------------------------------------------------- request dispatch
void processRequest(Conn& c) {
    size_t he = c.in.find("\r\n\r\n");
    if (he == std::string::npos) {
        if (c.in.size() > kMaxRequest) { c.out = error(400, "bad_request", "header too large"); c.closeAfterWrite = true; }
        return;
    }
    std::string head = c.in.substr(0, he);
    std::string method, target;
    {
        size_t a = head.find(' '), b = head.find(' ', a + 1);
        if (a == std::string::npos || b == std::string::npos) { c.out = error(400, "bad_request", "bad request line"); c.closeAfterWrite = true; return; }
        method = head.substr(0, a); target = head.substr(a + 1, b - a - 1);
    }
    auto header = [&](const char* name) -> std::string {
        size_t p = 0, nl = strlen(name);
        while ((p = head.find("\r\n", p)) != std::string::npos) {
            p += 2;
            if (strncasecmp(head.c_str() + p, name, nl) == 0 && head[p + nl] == ':') {
                size_t v = p + nl + 1, e = head.find("\r\n", v);
                while (v < head.size() && head[v] == ' ') v++;
                return head.substr(v, (e == std::string::npos ? head.size() : e) - v);
            }
        }
        return "";
    };
    size_t clen = strtoul(header("Content-Length").c_str(), nullptr, 10);
    if (clen > 4096) { c.out = error(400, "bad_request", "body too large"); c.closeAfterWrite = true; return; }
    if (c.in.size() < he + 4 + clen) return;  // wait for the body
    std::string body = c.in.substr(he + 4, clen);
    c.in.erase(0, he + 4 + clen);

    size_t qm = target.find('?');
    std::string path = target.substr(0, qm), query = qm == std::string::npos ? "" : target.substr(qm + 1);

    if (path == "/api/v1/live" && strcasecmp(header("Upgrade").c_str(), "websocket") == 0) {
        if (liveCount() >= kMaxLive) { c.out = error(503, "busy", "4 live clients already"); c.closeAfterWrite = true; return; }
        std::string key = header("Sec-WebSocket-Key");
        if (key.empty()) { c.out = error(400, "bad_request", "no Sec-WebSocket-Key"); c.closeAfterWrite = true; return; }
        c.out = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                wsAccept(key) + "\r\n\r\n";
        c.ws = true;
        float hz = strtof(qparam(query, "hz").c_str(), nullptr);
        c.hz = (hz >= 0.2f && hz <= 4) ? hz : 1;
        c.nextSend = 0;
        platLog("live client, %zu total", liveCount());
        return;
    }
    c.out = handle(method, path, query, header("Authorization"), body, header("Origin"), c.peer);
    c.closeAfterWrite = true;
}

void closeConn(Conn& c) {
    if (c.fd >= 0) close(c.fd);
    c = Conn();
}

int openListen() {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(SWMON_HTTP_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (sockaddr*)&a, sizeof a) < 0 || listen(fd, 4) < 0) { close(fd); return -1; }
    setNonBlock(fd);
    return fd;
}

void sendBeacon() {
    if (g_beacon < 0) {
        g_beacon = socket(AF_INET, SOCK_DGRAM, 0);
        if (g_beacon < 0) return;
        int one = 1;
        setsockopt(g_beacon, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    }
    uint32_t ip = platIpv4();
    if (!ip) return;
    JsonW j; j.obj().kvi("swmon", 1).kvi("port", SWMON_HTTP_PORT).kv("name", g_info.name).kv("ip", ipStr(ip)).end();
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(SWMON_BEACON_PORT); a.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendto(g_beacon, j.s.data(), j.s.size(), 0, (sockaddr*)&a, sizeof a);
    // 255.255.255.255 did not arrive on a real network (29.12.2026); also send to the /24 broadcast address.
    a.sin_addr.s_addr = ip | htonl(0xFF);
    sendto(g_beacon, j.s.data(), j.s.size(), 0, (sockaddr*)&a, sizeof a);
}

// After sleep or a network change the console's listening socket can die without any error: the port
// just answers "connection refused". So the sockets are reopened instead of trusted.
void closeNet(bool everything) {
    if (g_listen >= 0) { close(g_listen); g_listen = -1; }
    if (g_beacon >= 0) { close(g_beacon); g_beacon = -1; }
    if (!everything) return;
    for (auto& c : g_conns) closeConn(c);
    g_mdns.close();
}

}  // namespace

void serverRun(volatile bool* running) {
    g_running = running;
    platInfo(g_info);
    g_hwOk = platHw(g_hw);
    g_pair.load();
    unlock::begin(uv::trialState() != nullptr);  // before uv::boot() moves the trial on

    uint64_t nextBeacon = 0, nextListenTry = 0, nextIpCheck = 0, lastAccept = platMonoMs();
    uint64_t prevMono = platMonoMs(), prevWall = platNowMs();
    uint32_t netIp = platIpv4();
    int listenFails = 0;
    bool logListen = true, asleep = false;
    while (*g_running) {
        // Sockets or SD writes left open during sleep or shutdown can hang the console.
        Power power = platPowerPoll();
        if (power == Power::Off) {
            platLog("power: shutting down or rebooting, swmon exits");
            closeNet(true);
            unlock::cancel();
            platShutdown();  // does not return
        }
        if (power == Power::Down) {
            if (!asleep) { platLog("power: going to sleep or off"); closeNet(true); unlock::cancel(); platPowerRelease(); asleep = true; }
            platPowerAck();
        } else if (power == Power::Up) {
            platPowerAck();
            if (asleep) { asleep = false; prevMono = 0; }  // 0 makes the check below reopen everything
        }
        if (asleep) { platSleepMs(100); continue; }
        uint64_t now = platMonoMs(), wall = platNowMs();
        const char* why = nullptr;
        if (now - prevMono > 10000 || (wall && prevWall && wall > prevWall + 10000)) why = "woke up";
        prevMono = now; prevWall = wall;
        if (now >= nextIpCheck) {
            nextIpCheck = now + 2000;
            uint32_t ip = platIpv4();
            if (ip != netIp) { netIp = ip; why = "address changed"; }
        }
        if (why) {
            platLog("network: %s, reopening sockets", why);
            closeNet(true);
            nextListenTry = now; nextBeacon = now; lastAccept = now; logListen = true;
        } else if (g_listen >= 0 && now - lastAccept > 30000) {
            closeNet(false);  // nobody has connected for a while: fresh listener, live clients stay
            nextListenTry = now; lastAccept = now;
        }
        if (g_listen < 0 && now >= nextListenTry) {
            g_listen = openListen();
            if (g_listen < 0) {  // network not ready yet
                nextListenTry = now + 5000; logListen = true;
                platLog("listen failed, errno %d (retry in 5 s)", errno);
                if (netIp && ++listenFails >= 4) { platLog("network: restarting the socket service"); closeNet(true); platNetReset(); listenFails = 0; }
            } else {
                if (logListen) platLog("listening on %d", SWMON_HTTP_PORT);
                logListen = false; listenFails = 0;
            }
        }
        if (!g_mdns.ready() && now >= nextListenTry) g_mdns.open();
        if (now >= nextBeacon) { sendBeacon(); nextBeacon = now + 2000; }
        if (g_powerAsked >= 0 && now >= g_powerAt) {
            bool reboot = g_powerAsked == 1;
            g_powerAsked = -1;
            if (reboot) unlock::armOnce();  // nobody is at the console to get it past the lock screen
            platPower(reboot);  // psc then tells us to close up, see the top of the loop
        }

        // an undervolt trial: put the old values back on the card right after the console started
        if (!uv::bootDone()) uv::boot(platSdReady());

        unlock::step();

        // push live frames
        bool anyLive = false;
        for (auto& c : g_conns) {
            if (c.fd < 0 || !c.ws) continue;
            anyLive = true;
            if (now >= c.nextSend && c.out.size() < 16384) {
                wsSend(c, stateJson(freshState()));
                c.nextSend = now + (uint64_t)(1000 / c.hz);
            }
        }

        // poll
        pollfd fds[kMaxConns + 2];
        int idx[kMaxConns + 2];
        int n = 0;
        if (g_listen >= 0) { fds[n] = {g_listen, POLLIN, 0}; idx[n++] = -1; }
        if (g_mdns.ready()) { fds[n] = {g_mdns.fd(), POLLIN, 0}; idx[n++] = -2; }
        for (size_t i = 0; i < kMaxConns; i++) {
            Conn& c = g_conns[i];
            if (c.fd < 0) continue;
            fds[n] = {c.fd, (short)(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0};
            idx[n++] = (int)i;
        }
        int timeout = g_pair.watching() || unlock::active() ? 50 : anyLive ? 100 : 250;
        int r = poll(fds, n, timeout);
        if (r < 0 && errno != EINTR) {
            platLog("poll failed, errno %d", errno);
            closeNet(true);
            platNetReset();
            nextListenTry = platMonoMs() + 1000; logListen = true;
            platSleepMs(1000);
            continue;
        }

        if (g_pair.watching() || true) g_pair.tick(platMonoMs(), g_pair.watching() && platPairComboPressed());
        // close idle HTTP connections (browsers open spare sockets that never send anything)
        for (auto& c : g_conns) if (c.fd >= 0 && !c.ws && platMonoMs() - c.lastActive > 5000) closeConn(c);
        if (r <= 0) continue;
        for (int k = 0; k < n; k++) {
            if (!fds[k].revents) continue;
            if (idx[k] == -1) {
                sockaddr_in from{};
                socklen_t fromLen = sizeof from;
                int fd = accept(g_listen, (sockaddr*)&from, &fromLen);
                if (fd < 0) {
                    int e = errno;
                    if (e == EAGAIN || e == EWOULDBLOCK || e == EINTR) continue;
                    platLog("accept failed, errno %d", e);
                    if (e == EBADF || e == ENOTSOCK || e == EINVAL) { close(g_listen); g_listen = -1; nextListenTry = platMonoMs() + 1000; }
                    continue;
                }
                lastAccept = platMonoMs();
                Conn* slot = nullptr;
                for (auto& c : g_conns) if (c.fd < 0) { slot = &c; break; }
                if (!slot) {  // full: drop the oldest plain HTTP connection, never a live one
                    Conn* old = nullptr;
                    for (auto& c : g_conns) if (!c.ws && (!old || c.lastActive < old->lastActive)) old = &c;
                    if (old) { closeConn(*old); slot = old; }
                }
                if (!slot) { close(fd); continue; }
                setNonBlock(fd);
                slot->fd = fd;
                slot->peer = from.sin_addr.s_addr;
                slot->lastActive = platMonoMs();
                continue;
            }
            if (idx[k] == -2) { g_mdns.handle(platIpv4()); continue; }
            Conn& c = g_conns[idx[k]];
            if (fds[k].revents & (POLLERR | POLLHUP | POLLNVAL)) { closeConn(c); continue; }
            if (fds[k].revents & POLLIN) {
                char buf[2048];
                ssize_t got = recv(c.fd, buf, sizeof buf, 0);
                if (got <= 0) { closeConn(c); continue; }
                c.lastActive = platMonoMs();
                c.in.append(buf, got);
                if (c.ws) { if (!wsReceive(c)) { closeConn(c); continue; } }
                else if (c.out.empty()) processRequest(c);
            }
            if ((fds[k].revents & POLLOUT) && !c.out.empty()) {
                ssize_t sent = send(c.fd, c.out.data(), c.out.size(), 0);
                if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { closeConn(c); continue; }
                if (sent > 0) { c.out.erase(0, sent); c.lastActive = platMonoMs(); }  // a slow reply is not idle
                if (c.out.empty() && c.closeAfterWrite) closeConn(c);
            }
        }
    }
    for (auto& c : g_conns) closeConn(c);
    if (g_listen >= 0) close(g_listen);
    if (g_beacon >= 0) close(g_beacon);
    g_mdns.close();
}
