#include "uv.hpp"
#include "core.hpp"
#include "json.hpp"
#include "store.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace uv {
namespace {

const char* kKip = "/atmosphere/kips/hoc.kip";
// Horizon OC keeps a copy of the kip settings in an ini with the kip's crc32. If they disagree at
// boot, the ini wins and Horizon OC rewrites the kip. Which file it is depends on its version, so
// the one whose crc32 matches the kip is used.
const char* kInis[] = {"/config/horizon-oc/config.ini", "/config/horizon-oc/kip/current.ini"};
const char* kTrial = "/config/swmon/uv/trial.ini";
const char* kLast = "/config/swmon/uv/last.ini";
const char* kRestore = "/config/swmon/uv/restore";
// The values as they were before NXCockpit first changed anything, written once.
const char* kOriginal = "/config/swmon/uv/original.ini";

// "CUST" table in the kip: word 0 is the layout revision, word 1 the kip version. The words used here
// are at the same place in revisions 7 and 8.
const int kWords = 54;

struct Param {
    const char* key;   // name in the protocol
    const char* ini;   // name in Horizon OC's ini
    int word;          // index in the CUST table
    int min, max, step;
    int maxStep;       // how far one trial may go toward less voltage
    int risk;          // +1: a bigger number means less voltage, -1: a smaller one does
    int def;           // what Horizon OC ships with (customize.cpp, the same in kip 250..300)
};
const Param kMariko[] = {
    {"cpu_uv_low", "mariko_cpu_uv_low", 39, 0, 8, 1, 1, 1, 0},
    {"cpu_uv_high", "mariko_cpu_uv_high", 40, 0, 13, 1, 1, 1, 0},
    {"cpu_vmin_low", "mariko_cpu_low_vmin", 42, 550, 750, 5, 20, -1, 620},
    {"cpu_vmin_high", "mariko_cpu_high_vmin", 43, 650, 900, 5, 25, -1, 750},
    {"gpu_table", "mariko_gpu_uv", 50, 0, 4, 1, 1, 1, 2},
    {"gpu_offset", "common_gpu_volt_offset", 53, -50, 20, 5, 10, -1, 0},
    {"gpu_vmin", "mariko_gpu_vmin", 51, 480, 795, 5, 20, -1, 610},
};
const Param kErista[] = {
    {"cpu_uv", "erista_cpu_uv", 35, 0, 5, 1, 1, 1, 0},
    {"cpu_vmin", "erista_cpu_vmin", 36, 750, 900, 25, 25, -1, 825},
    {"gpu_table", "erista_gpu_uv", 48, 0, 2, 1, 1, 1, 0},
    {"gpu_offset", "common_gpu_volt_offset", 53, -50, 20, 5, 10, -1, 0},
    {"gpu_vmin", "erista_gpu_vmin", 49, 675, 875, 5, 20, -1, 810},
};

struct Table {
    long off = -1;             // byte offset of "CUST"
    uint32_t w[kWords] = {};
    uint32_t crc = 0;          // of the whole file
};
struct Change { std::string key; int from = 0, to = 0; };
struct Trial {
    std::string state, ini;    // state: armed, running
    uint64_t wall = 0, mono = 0;
    std::vector<Change> changes;
};

Trial g_trial;
bool g_loaded = false, g_bootDone = false;

// Horizon OC versions whose table was checked against its source (2.6.0 to 3.0.0): anything else
// is left alone.
bool knownVersion(const Table& t) { return t.w[1] >= 260 && t.w[1] <= 300; }

// ---------------------------------------------------------------- files
uint32_t crcStep(uint32_t c, const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
    }
    return c;
}

// Reads the table and the file's crc32. patch/patchOff: bytes to substitute, to get the crc32 the
// file will have after writing them.
bool scanKip(Table& t, const uint8_t* patch = nullptr, long patchOff = 0, size_t patchLen = 0) {
    FILE* f = fopen(sdPath(kKip).c_str(), "rb");
    if (!f) return false;
    static uint8_t buf[4096 + 3];
    uint32_t c = 0xFFFFFFFFu;
    long pos = 0;
    size_t carry = 0, n;
    t.off = -1;
    int found = 0;
    while ((n = fread(buf + carry, 1, 4096, f)) > 0) {
        uint8_t* fresh = buf + carry;
        if (t.off < 0 || !patch)
            for (size_t i = 0; i + 4 <= carry + n; i++)
                if (!memcmp(buf + i, "CUST", 4)) {
                    long at = pos - (long)carry + (long)i;
                    if (at != t.off) { if (!found++) t.off = at; }
                }
        static uint8_t tmp[4096];
        memcpy(tmp, fresh, n);
        for (size_t i = 0; patch && i < n; i++) {
            long at = pos + (long)i - patchOff;
            if (at >= 0 && at < (long)patchLen) tmp[i] = patch[at];
        }
        c = crcStep(c, tmp, n);
        pos += (long)n;
        size_t keep = carry + n < 3 ? carry + n : 3;
        memmove(buf, buf + carry + n - keep, keep);
        carry = keep;
    }
    bool ok = !ferror(f) && found == 1 && t.off >= 0 && t.off + 4 + kWords * 4 <= pos;
    if (ok) ok = !fseek(f, t.off + 4, SEEK_SET) && fread(t.w, 4, kWords, f) == (size_t)kWords;
    fclose(f);
    t.crc = ~c;
    return ok && (t.w[0] == 7 || t.w[0] == 8) && t.w[1] >= 240 && t.w[1] < 400;
}

std::string readAll(const std::string& rel, size_t max = 65536) {
    std::string d;
    FILE* f = fopen(sdPath(rel).c_str(), "rb");
    if (!f) return d;
    char b[1024];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0 && d.size() <= max) d.append(b, n);
    fclose(f);
    if (d.size() > max) d.clear();  // too large to rewrite safely
    return d;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Finds key in [values]. lineAt/lineEnd: the whole line; body: where a missing key can be inserted.
bool iniFind(const std::string& d, const std::string& key, size_t& lineAt, size_t& lineEnd, size_t& body, std::string& val) {
    bool in = false;
    body = std::string::npos;
    for (size_t p = 0; p < d.size();) {
        size_t e = d.find('\n', p), next = e == std::string::npos ? d.size() : e + 1;
        std::string l = trim(d.substr(p, next - p));
        if (!l.empty() && l[0] == '[') {
            in = l == "[values]";
            if (in) body = next;
        } else if (in) {
            size_t eq = l.find('=');
            if (eq != std::string::npos && trim(l.substr(0, eq)) == key) {
                lineAt = p; lineEnd = next; val = trim(l.substr(eq + 1));
                return true;
            }
        }
        p = next;
    }
    return false;
}

bool iniSet(std::string& d, const std::string& key, uint32_t v) {
    size_t at, end, body;
    std::string old;
    std::string nl = d.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string line = key + "=" + std::to_string(v) + nl;
    if (iniFind(d, key, at, end, body, old)) d.replace(at, end - at, line);
    else if (body != std::string::npos) {
        if (body && d[body - 1] != '\n') line = nl + line;
        d.insert(body, line);
    } else return false;
    return true;
}

uint32_t iniCrc(const std::string& d) {
    size_t at, end, body;
    std::string v;
    return iniFind(d, "crc32", at, end, body, v) ? (uint32_t)strtoul(v.c_str(), nullptr, 10) : 0;
}

// A rename cannot replace a file on FAT, so the old one is moved aside first. If power is lost in
// between, repairIni() brings it back.
bool replaceFile(const std::string& rel, const std::string& data) {
    std::string path = sdPath(rel), tmp = path + ".swmon-new", prev = path + ".swmon-prev";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = !fflush(f) && ok;
    ok = !fclose(f) && ok;
    if (!ok) { remove(tmp.c_str()); return false; }
    remove(prev.c_str());
    if (rename(path.c_str(), prev.c_str())) { remove(tmp.c_str()); return false; }
    if (rename(tmp.c_str(), path.c_str())) { rename(prev.c_str(), path.c_str()); return false; }
    remove(prev.c_str());
    platSdCommit();
    return true;
}

void repairIni() {
    for (const char* rel : kInis) {
        std::string prev = sdPath(rel) + ".swmon-prev";
        if (!fileExists(rel) && !rename(prev.c_str(), sdPath(rel).c_str())) platLog("uv: brought back %s", rel);
    }
}

const char* activeIni(const Table& t) {
    for (const char* rel : kInis)
        if (iniCrc(readAll(rel)) == t.crc) return rel;
    return nullptr;
}

const Param* params(size_t& n) {
    static int soc = -1;
    if (soc < 0) {
        Info i;
        platInfo(i);
        soc = i.soc == "mariko" ? 1 : i.soc == "erista" ? 0 : -1;
    }
    if (soc == 1) { n = sizeof kMariko / sizeof *kMariko; return kMariko; }
    if (soc == 0) { n = sizeof kErista / sizeof *kErista; return kErista; }
    n = 0;
    return nullptr;
}
const Param* findParam(const std::string& key) {
    size_t n;
    const Param* p = params(n);
    for (size_t i = 0; i < n; i++) if (key == p[i].key) return p + i;
    return nullptr;
}

// Writes the values to the kip and to Horizon OC's ini. When the two disagree Horizon OC takes the
// ini, so the file written first decides what an interrupted write turns into: going to new values
// the kip goes first (interrupted = old values), going back the ini goes first (also old values).
bool writeValues(const std::vector<Change>& ch, bool back, const std::string& iniPath) {
    Table t;
    if (!scanKip(t) || !knownVersion(t)) return false;
    uint32_t w[kWords];
    memcpy(w, t.w, sizeof w);
    for (const Change& c : ch) {
        const Param* p = findParam(c.key);
        if (!p) return false;
        w[p->word] = (uint32_t)(back ? c.from : c.to);
    }
    Table after;
    if (!scanKip(after, (const uint8_t*)w, t.off + 4, sizeof w)) return false;
    std::string ini = readAll(iniPath);
    if (ini.empty()) return false;
    for (const Change& c : ch)
        if (!iniSet(ini, findParam(c.key)->ini, (uint32_t)(back ? c.from : c.to))) return false;
    if (!iniSet(ini, "crc32", after.crc)) return false;

    auto kip = [&]() {
        FILE* f = fopen(sdPath(kKip).c_str(), "r+b");
        if (!f) return false;
        bool ok = true;
        for (int i = 0; ok && i < kWords; i++)  // only the words that change
            if (w[i] != t.w[i]) ok = !fseek(f, t.off + 4 + i * 4, SEEK_SET) && fwrite(&w[i], 4, 1, f) == 1;
        ok = !fflush(f) && ok;
        ok = !fclose(f) && ok;
        platSdCommit();
        return ok;
    };
    if (back) return replaceFile(iniPath, ini) && kip();
    return kip() && replaceFile(iniPath, ini);
}

// ---------------------------------------------------------------- trial record
std::string trialText(const Trial& t) {
    std::string s = "state=" + t.state + "\nini=" + t.ini + "\nwall=" + std::to_string(t.wall) + "\nmono=" + std::to_string(t.mono) + "\n";
    for (const Change& c : t.changes) s += "change=" + c.key + " " + std::to_string(c.from) + " " + std::to_string(c.to) + "\n";
    return s;
}

Trial parseTrial(const std::string& d) {
    Trial t;
    for (size_t p = 0; p < d.size();) {
        size_t e = d.find('\n', p);
        if (e == std::string::npos) e = d.size();
        std::string l = d.substr(p, e - p);
        p = e + 1;
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string k = l.substr(0, eq), v = trim(l.substr(eq + 1));
        if (k == "state") t.state = v;
        else if (k == "ini") t.ini = v;
        else if (k == "wall") t.wall = strtoull(v.c_str(), nullptr, 10);
        else if (k == "mono") t.mono = strtoull(v.c_str(), nullptr, 10);
        else if (k == "change") {
            char key[32];
            Change c;
            if (sscanf(v.c_str(), "%31s %d %d", key, &c.from, &c.to) == 3) { c.key = key; t.changes.push_back(c); }
        }
    }
    return t;
}

void load() {
    if (g_loaded) return;
    g_loaded = true;
    g_trial = parseTrial(readAll(kTrial));
}

void finish(const char* result) {
    mkdirs("/config/swmon/uv");
    Trial t = g_trial;
    t.state = result;
    writeFile(kLast, trialText(t));
    remove(sdPath(kTrial).c_str());
    platSdCommit();
    platLog("uv: trial ended: %s", result);
    g_trial = Trial();
}

// Was the console started again since the trial was written?
bool rebootedSince(const Trial& t) {
    uint64_t mono = platUptimeMs(), wall = platNowMs();
    if (mono < t.mono || !wall || !t.wall) return true;
    long long d = (long long)(wall - mono) - (long long)(t.wall - t.mono);
    return d > 90000 || d < -90000;  // the moment the console started moved
}



// Only while no trial is written: then the kip holds what the owner had.
void saveOriginal(const Table& t) {
    if (!g_trial.state.empty() || fileExists(kOriginal)) return;
    size_t n;
    const Param* p = params(n);
    std::string s;
    for (size_t i = 0; i < n; i++) s += std::string(p[i].key) + "=" + std::to_string((int32_t)t.w[p[i].word]) + "\n";
    if (s.empty() || !mkdirs("/config/swmon/uv") || !writeFile(kOriginal, s)) return;
    platSdCommit();
    platLog("uv: saved the values as they are now to %s", kOriginal);
}

bool original(const std::string& d, const char* key, int& v) {
    std::string at = "\n" + d, k = std::string("\n") + key + "=";
    size_t i = at.find(k);
    if (i == std::string::npos) return false;
    v = atoi(at.c_str() + i + k.size());
    return true;
}

// Whether the console runs the kip at all (hekate can start it without): the system then offers the
// kip's RAM clock. 1 yes, 0 no, -1 cannot tell.
int kipActive(const Table& t) {
    uint32_t kipKhz = t.w[6], maxKhz = platMaxRamKhz();  // word 6: Mariko RAM max clock
    if (t.w[4] > kipKhz) kipKhz = t.w[4];                // word 4: Erista
    if (!maxKhz || kipKhz <= 1700000) return -1;
    return maxKhz + 50000 >= kipKhz ? 1 : 0;
}

}  // namespace

bool bootDone() { return g_bootDone; }

void boot(bool mayRestore) {
    if (g_bootDone) return;
    load();
    repairIni();
    if (g_trial.state.empty()) { g_bootDone = true; return; }
    if (!rebootedSince(g_trial)) { g_bootDone = true; return; }  // only swmon was restarted
    if (g_trial.state == "running") { finish("reverted"); g_bootDone = true; return; }
    if (!mayRestore) return;  // give Horizon OC a moment to finish reading its files
    Table t;
    bool haveTable = scanKip(t);
    int active = haveTable ? kipActive(t) : -1;
    if (!writeValues(g_trial.changes, true, g_trial.ini)) {
        static int fails = 0;
        platLog("uv: could not put the old values back (attempt %d)", ++fails);
        if (fails >= 5) g_bootDone = true;  // the record stays, the next start tries again
        return;
    }
    platLog("uv: old values are back on the card");
    g_bootDone = true;
    if (active == 0) { finish("not_loaded"); return; }
    g_trial.state = "running";
    g_trial.wall = platNowMs();
    g_trial.mono = platUptimeMs();
    writeFile(kTrial, trialText(g_trial));
    platSdCommit();
}

const char* trialState() {
    load();
    return g_trial.state == "armed" ? "armed" : g_trial.state == "running" ? "running" : nullptr;
}

void json(JsonW& j, int autostart) {
    load();
    Info info;
    platInfo(info);
    Table t;
    bool have = scanKip(t);
    const char* ini = have ? activeIni(t) : nullptr;
    const char* reason = !have ? "no_kip" : !knownVersion(t) ? "unknown_version" : !ini ? "kip_mismatch" : autostart == 0 ? "need_autostart"
                         : kipActive(t) == 0 ? "kip_not_loaded" : nullptr;
    size_t n;
    const Param* p = params(n);
    if (!p) reason = "unknown_soc";
    if (have && ini && knownVersion(t)) saveOriginal(t);
    std::string orig = readAll(kOriginal);
    j.obj().kvb("supported", !reason);
    j.key("reason"); if (reason) j.str(reason); else j.null();
    j.kv("soc", info.soc).kvi("ram_max_mhz", platMaxRamKhz() / 1000);
    j.key("params").arr();
    for (size_t i = 0; have && i < n; i++) {
        j.obj().kv("key", p[i].key).kvi("value", (int32_t)t.w[p[i].word]).kvi("min", p[i].min).kvi("max", p[i].max)
         .kvi("step", p[i].step).kvi("max_step", p[i].maxStep).kvi("risk", p[i].risk);
        if (knownVersion(t)) j.kvi("def", p[i].def);
        int o;
        if (original(orig, p[i].key, o)) j.kvi("orig", o);
        j.end();
    }
    j.endArr();
    auto changes = [&](const Trial& tr) {
        j.obj().kv("state", tr.state).key("changes").arr();
        for (const Change& c : tr.changes) j.obj().kv("key", c.key).kvi("from", c.from).kvi("to", c.to).end();
        j.endArr().end();
    };
    j.key("trial"); if (!g_trial.state.empty()) changes(g_trial); else j.null();
    Trial last = parseTrial(readAll(kLast));
    j.key("last"); if (!last.state.empty()) changes(last); else j.null();
    j.end();
}

std::string tryValues(const std::string& body, int autostart, std::string& msg) {
    load();
    if (g_trial.state == "running") { msg = "keep or cancel the running trial first"; return "trial_running"; }
    if (autostart == 0) { msg = "turn on swmon autostart first: it is what brings the old values back"; return "need_autostart"; }
    // a trial that was written but not booted yet is replaced
    if (g_trial.state == "armed") {
        if (!writeValues(g_trial.changes, true, g_trial.ini)) { msg = "could not put the old values back"; return "internal"; }
        finish("cancelled");
    }
    Table t;
    if (!scanKip(t)) { msg = "no supported Horizon OC kip on the card"; return "no_kip"; }
    if (!knownVersion(t)) { msg = "this Horizon OC version is not known to swmon, nothing changed"; return "unknown_version"; }
    const char* ini = activeIni(t);
    if (!ini) { msg = "kip and Horizon OC settings differ: save the KIP settings in Horizon OC and restart"; return "kip_mismatch"; }
    if (kipActive(t) == 0) { msg = "the console was started without the kip"; return "kip_not_loaded"; }
    size_t n;
    const Param* p = params(n);
    saveOriginal(t);
    std::string orig = readAll(kOriginal);
    Trial tr;
    for (size_t i = 0; i < n; i++) {
        int64_t v;
        if (!jsonInt(body, p[i].key, v)) continue;
        int cur = (int32_t)t.w[p[i].word];
        if (v == cur) continue;
        if (v < p[i].min || v > p[i].max || (v - p[i].min) % p[i].step) {
            msg = std::string(p[i].key) + " must be " + std::to_string(p[i].min) + ".." + std::to_string(p[i].max) + " in steps of " + std::to_string(p[i].step);
            return "over_limit";
        }
        // the shipped value and the one the owner started with may be taken in one go
        int o;
        bool known = v == p[i].def || (original(orig, p[i].key, o) && v == o);
        if (!known && (v - cur) * p[i].risk > p[i].maxStep) {
            msg = std::string(p[i].key) + ": at most " + std::to_string(p[i].maxStep) + " toward less voltage in one trial";
            return "step_too_big";
        }
        tr.changes.push_back({p[i].key, cur, (int)v});
    }
    if (tr.changes.empty()) { msg = "nothing to change"; return "bad_request"; }
    // copies for putting the card right from a computer if the console does not even get to swmon
    std::string iniRel = ini, dir = iniRel.substr(0, iniRel.rfind('/'));
    if (!mkdirs(std::string(kRestore) + "/atmosphere/kips") || !mkdirs(kRestore + dir) ||
        !copyFile(kKip, std::string(kRestore) + kKip) || !copyFile(iniRel, kRestore + iniRel)) {
        msg = "could not write the recovery copy, nothing changed";
        return "internal";
    }
    writeFile(std::string(kRestore) + "/README.txt",
              "Copies made before the last undervolt trial. If the console does not start:\n"
              "copy the atmosphere and config folders from here to the root of the SD card.\n");
    tr.state = "armed";
    tr.ini = iniRel;
    tr.wall = platNowMs();
    tr.mono = platUptimeMs();
    // the record goes first: whatever happens to the writes, the next start undoes them
    if (!writeFile(kTrial, trialText(tr))) { msg = "could not write the trial record, nothing changed"; return "internal"; }
    platSdCommit();
    g_trial = tr;
    if (!writeValues(tr.changes, false, tr.ini)) {
        writeValues(tr.changes, true, tr.ini);
        finish("failed");
        msg = "could not write the new values";
        return "internal";
    }
    for (const Change& c : tr.changes) platLog("uv: trial %s %d -> %d", c.key.c_str(), c.from, c.to);
    return "";
}

std::string keep(std::string& msg) {
    load();
    if (g_trial.state != "running") { msg = "no trial is running (restart the console first)"; return "no_trial"; }
    if (!writeValues(g_trial.changes, false, g_trial.ini)) {
        writeValues(g_trial.changes, true, g_trial.ini);
        msg = "could not write the values";
        return "internal";
    }
    finish("kept");
    return "";
}

std::string cancel(std::string& msg) {
    load();
    if (g_trial.state.empty()) { msg = "no trial"; return "no_trial"; }
    // the card already has the old values while running; a written but not booted trial is undone here
    if (g_trial.state == "armed" && !writeValues(g_trial.changes, true, g_trial.ini)) {
        msg = "could not put the old values back";
        return "internal";
    }
    finish(g_trial.state == "armed" ? "cancelled" : "reverted");
    return "";
}

}  // namespace uv
