#include "store.hpp"
#include "core.hpp"
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

static const char* kClientsFile = "/config/swmon/clients.tsv";
static const size_t kMaxClients = 8;
static const uint64_t kPairTimeoutMs = 60000;

std::string sdPath(const std::string& p) { return std::string(platSdRoot()) + p; }

bool mkdirs(const std::string& rel) {
    std::string full = sdPath(rel), cur;
    size_t root = std::string(platSdRoot()).size();
    for (size_t i = 0; i <= full.size(); i++) {
        if (i == full.size() || full[i] == '/') {
            cur = full.substr(0, i);
            if (i > root && !cur.empty()) mkdir(cur.c_str(), 0777);
        }
    }
    struct stat st;
    return stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static const char* kPrev = ".swmon-prev";

// A rename cannot replace a file on FAT, so the old one is moved aside first. If power is lost in
// between, recoverFile() brings it back.
bool writeFile(const std::string& rel, const std::string& data) {
    std::string path = sdPath(rel), tmp = path + ".tmp", prev = path + kPrev;
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = (fflush(f) == 0) && ok;
    ok = (fclose(f) == 0) && ok;
    if (!ok) { remove(tmp.c_str()); return false; }
    recoverFile(rel);
    if (fileExists(rel)) {
        remove(prev.c_str());
        if (rename(path.c_str(), prev.c_str())) { remove(tmp.c_str()); return false; }
    }
    if (rename(tmp.c_str(), path.c_str())) {
        rename(prev.c_str(), path.c_str());
        remove(tmp.c_str());
        return false;
    }
    remove(prev.c_str());
    platSdCommit();
    return true;
}

void recoverFile(const std::string& rel) {
    std::string path = sdPath(rel), prev = path + kPrev;
    if (!fileExists(rel) && !rename(prev.c_str(), path.c_str())) {
        platSdCommit();
        platLog("brought back %s", rel.c_str());
    }
}

void removeFile(const std::string& rel) {
    std::string path = sdPath(rel);
    remove((path + kPrev).c_str());
    remove(path.c_str());
    platSdCommit();
}

bool copyFile(const std::string& from, const std::string& to) {
    FILE* a = fopen(sdPath(from).c_str(), "rb");
    if (!a) return false;
    FILE* b = fopen(sdPath(to).c_str(), "wb");
    if (!b) { fclose(a); return false; }
    static char buf[16384];
    size_t n; bool ok = true;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0)
        if (fwrite(buf, 1, n, b) != n) { ok = false; break; }
    fclose(a);
    ok = (fclose(b) == 0) && ok;
    return ok;
}

bool fileExists(const std::string& rel) {
    struct stat st;
    return stat(sdPath(rel).c_str(), &st) == 0;
}

std::vector<std::string> listDir(const std::string& rel) {
    std::vector<std::string> out;
    DIR* d = opendir(sdPath(rel).c_str());
    if (!d) return out;
    while (dirent* e = readdir(d))
        if (e->d_name[0] != '.') out.push_back(e->d_name);
    closedir(d);
    return out;
}

std::string stamp(uint64_t ms) {
    time_t t = (time_t)(ms / 1000);
    struct tm tmv;
    gmtime_r(&t, &tmv);  // console clock; the page shows it as is
    char b[32];
    strftime(b, sizeof b, "%Y%m%d-%H%M%S", &tmv);
    return b;
}

static std::string randHex(size_t bytes) {
    uint8_t r[32];
    platRandom(r, bytes);
    static const char* hx = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < bytes; i++) { s += hx[r[i] >> 4]; s += hx[r[i] & 15]; }
    return s;
}

void Pairing::load() {
    clients_.clear();
    recoverFile(kClientsFile);
    FILE* f = fopen(sdPath(kClientsFile).c_str(), "rb");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        std::string l(line);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        size_t a = l.find('\t'), b = a == std::string::npos ? a : l.find('\t', a + 1);
        if (a != 32 || b == std::string::npos) continue;
        Client c;
        c.token = l.substr(0, a);
        c.addedMs = strtoull(l.substr(a + 1, b - a - 1).c_str(), nullptr, 10);
        c.name = l.substr(b + 1);
        clients_.push_back(c);
    }
    fclose(f);
}

void Pairing::save() const {
    mkdirs("/config/swmon");
    std::string s;
    for (auto& c : clients_) s += c.token + "\t" + std::to_string(c.addedMs) + "\t" + c.name + "\n";
    writeFile(kClientsFile, s);
}

bool Pairing::valid(const std::string& t) const {
    if (t.size() != 32) return false;
    for (auto& c : clients_) {
        unsigned diff = 0;  // constant-time compare
        for (size_t i = 0; i < 32; i++) diff |= (unsigned)(c.token[i] ^ t[i]);
        if (!diff) return true;
    }
    return false;
}

std::string Pairing::add(const std::string& name) {
    Client c{randHex(16), name, platNowMs()};
    for (auto& ch : c.name) if (ch == '\t' || ch == '\n' || ch == '\r') ch = ' ';
    clients_.push_back(c);
    while (clients_.size() > kMaxClients) clients_.erase(clients_.begin());
    save();
    return c.token;
}

bool Pairing::remove(const std::string& t) {
    for (size_t i = 0; i < clients_.size(); i++)
        if (clients_[i].token == t) { clients_.erase(clients_.begin() + i); save(); return true; }
    return false;
}

std::string Pairing::start(const std::string& name, const std::string& source, uint32_t peer) {
    uint64_t now = platMonoMs();
    // asking again replaces this client's own waiting request
    for (size_t i = 0; i < pending_.size();)
        if (!pending_[i].approved && pending_[i].source == source) pending_.erase(pending_.begin() + i); else i++;
    Pending p{randHex(16), name, "", source, peer, now, false, false};
    for (auto& o : pending_)
        if (!o.approved && now - o.startMs <= kPairTimeoutMs) o.contested = p.contested = true;
    if (p.contested) platLog("pair: requests from different clients overlap, none of them can be approved");
    pending_.push_back(p);
    if (pending_.size() > 4) pending_.erase(pending_.begin());
    platPairWatch(true);
    platLog("pair request %s from '%s'", p.id.c_str(), name.c_str());
    return p.id;
}

const Pairing::Pending* Pairing::find(const std::string& id, uint32_t peer) const {
    for (auto& p : pending_) if (p.id == id && p.peer == peer) return &p;
    return nullptr;
}

bool Pairing::watching() const {
    uint64_t now = platMonoMs();
    for (auto& p : pending_)
        if (!p.approved && !p.contested && now - p.startMs <= kPairTimeoutMs) return true;
    return false;
}

void Pairing::tick(uint64_t now, bool combo) {
    // drop requests that expired more than a minute ago (status still answers "expired" for a while)
    for (size_t i = 0; i < pending_.size();)
        if (now - pending_[i].startMs > 2 * kPairTimeoutMs) pending_.erase(pending_.begin() + i); else i++;
    if (combo) {
        // at most one waiting request is uncontested, so one press approves one client
        for (Pending& p : pending_) {
            if (!p.approved && !p.contested && now - p.startMs <= kPairTimeoutMs) {
                p.approved = true;
                p.token = add(p.name);
                platLog("pair %s approved", p.id.c_str());
                break;
            }
        }
    }
    if (!watching()) platPairWatch(false);
}
