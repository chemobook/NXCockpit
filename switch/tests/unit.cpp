// Unit tests for pairing, safe file writes and the request reader. Run: make -C switch/tests
#include "../source/core.hpp"
#include "../source/json.hpp"
#include "../source/store.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

// the few platform functions store.cpp needs
static uint64_t g_now = 1000000;
uint64_t platMonoMs() { return g_now; }
uint64_t platNowMs() { return g_now; }
bool platRandom(void* buf, size_t len) {
    for (size_t i = 0; i < len; i++) ((uint8_t*)buf)[i] = (uint8_t)rand();
    return true;
}
void platPairWatch(bool) {}
void platSdCommit() {}
void platLog(const char*, ...) {}
static std::string g_root;
const char* platSdRoot() { return g_root.c_str(); }

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); g_failed++; } } while (0)

static std::string slurp(const std::string& rel) {
    FILE* f = fopen(sdPath(rel).c_str(), "rb");
    if (!f) return "<none>";
    char b[4096];
    size_t n = fread(b, 1, sizeof b, f);
    fclose(f);
    return std::string(b, n);
}

static void testPairing() {
    const uint32_t me = 1, stranger = 2;
    {   // the normal way
        Pairing p;
        std::string id = p.start("page", "me", me);
        CHECK(id.size() == 32);
        CHECK(p.watching());
        CHECK(!p.find(id, stranger));  // only the asker can read it
        p.tick(g_now, true);
        CHECK(p.find(id, me) && p.find(id, me)->approved);
        CHECK(p.valid(p.find(id, me)->token));
    }
    for (bool strangerFirst : {false, true}) {  // a stranger asks too: nobody gets in
        Pairing p;
        g_now += 200000;
        size_t before = p.clients().size();
        std::string a, b;
        if (strangerFirst) { b = p.start("page", "x", stranger); a = p.start("page", "me", me); }
        else { a = p.start("page", "me", me); b = p.start("page", "x", stranger); }
        CHECK(!p.watching());
        p.tick(g_now, true);
        CHECK(!p.find(a, me)->approved && !p.find(b, stranger)->approved);
        // spamming again, also after my request ran out, still does not get the stranger in
        g_now += 30000;
        b = p.start("page", "x", stranger);
        p.tick(g_now, true);
        CHECK(!p.find(b, stranger)->approved);
        CHECK(p.clients().size() == before);
    }
    {   // many sources push my request out of the list: theirs still cannot be approved
        Pairing p;
        g_now += 200000;
        p.start("page", "me", me);
        std::string last;
        for (int i = 0; i < 20; i++) last = p.start("page", "x" + std::to_string(i), 100 + i);
        p.tick(g_now, true);
        CHECK(!p.find(last, 119)->approved);
    }
    {   // once the other requests are gone, pairing works again
        Pairing p;
        g_now += 200000;
        p.start("page", "x", stranger);
        p.start("page", "me", me);
        g_now += 61000;
        std::string id = p.start("page", "me", me);
        p.tick(g_now, true);
        CHECK(p.find(id, me)->approved);
    }
    {   // asking again replaces my own request
        Pairing p;
        g_now += 200000;
        std::string first = p.start("page", "me", me), second = p.start("page", "me", me);
        CHECK(!p.find(first, me));
        p.tick(g_now, true);
        CHECK(p.find(second, me)->approved);
    }
    {   // too late
        Pairing p;
        g_now += 200000;
        std::string id = p.start("page", "me", me);
        g_now += 61000;
        p.tick(g_now, true);
        CHECK(!p.find(id, me)->approved);
    }
}

static void testFiles() {
    const char* rel = "/config/swmon/t.txt";
    CHECK(mkdirs("/config/swmon"));
    CHECK(writeFile(rel, "one") && slurp(rel) == "one");
    CHECK(writeFile(rel, "two") && slurp(rel) == "two");
    CHECK(!fileExists(std::string(rel) + ".swmon-prev") && !fileExists(std::string(rel) + ".tmp"));
    // power lost after the old file was moved aside
    CHECK(!rename(sdPath(rel).c_str(), (sdPath(rel) + ".swmon-prev").c_str()));
    recoverFile(rel);
    CHECK(slurp(rel) == "two");
    // the same, and the next thing that happens is a write
    CHECK(!rename(sdPath(rel).c_str(), (sdPath(rel) + ".swmon-prev").c_str()));
    CHECK(writeFile(rel, "three") && slurp(rel) == "three");
    // a removed file stays removed, even with an old copy left behind
    FILE* f = fopen((sdPath(rel) + ".swmon-prev").c_str(), "wb");
    CHECK(f != nullptr);
    if (f) fclose(f);
    removeFile(rel);
    recoverFile(rel);
    CHECK(!fileExists(rel));
    // paired clients survive a cut-off write
    Pairing p;
    p.load();
    std::string token = p.add("laptop");
    const char* clients = "/config/swmon/clients.tsv";
    CHECK(!rename(sdPath(clients).c_str(), (sdPath(clients) + ".swmon-prev").c_str()));
    Pairing again;
    again.load();
    CHECK(again.valid(token));
}

static void testJson() {
    int64_t n = 0;
    bool b = false;
    std::string s;
    CHECK(jsonInt("{\"cpu_mhz\":1887}", "cpu_mhz", n) && n == 1887);
    CHECK(jsonInt(" { \"a\" : -5 , \"b\":[1,{\"c\":null}] } ", "a", n) && n == -5);
    CHECK(jsonBool("{\"on\":false}", "on", b) && !b);
    CHECK(jsonStr("{\"client\":\"a \\\"b\\\" \\u0416 \\ud83d\\ude00\"}", "client", s) && s == "a \"b\" \xD0\x96 \xF0\x9F\x98\x80");
    CHECK(jsonStr("{\"client\":\"\xD0\x96\xD0\x96\"}", "client", s, 3) && s == "\xD0\x96");
    const char* bad[] = {
        "{\"cpu_mhz\":1887garbage}", "{\"cpu_mhz\":truegarbage}", "{\"cpu_mhz\":1887", "{\"cpu_mhz\":1887}x",
        "{\"cpu_mhz\":1887,}", "{\"cpu_mhz\":01}", "{\"cpu_mhz\":1.}", "[{\"cpu_mhz\":1887}]", "\"cpu_mhz\":1887",
        "{\"cpu_mhz\":1,\"cpu_mhz\":2}", "{\"a\":\"\\q\",\"cpu_mhz\":1}", "{\"a\":\"\\ud800\",\"cpu_mhz\":1}", "", "{",
    };
    for (const char* body : bad) { CHECK(!jsonValid(body)); CHECK(!jsonInt(body, "cpu_mhz", n)); }
    CHECK(!jsonValid(std::string("{}\0x", 4)));
    CHECK(!jsonValid("{\"a\":" + std::string(5000, '[') + std::string(5000, ']') + "}"));
    // a key inside a string or a nested object is not a key of the request
    CHECK(jsonValid("{\"x\":{\"reboot\":true},\"y\":\"\\\"reboot\\\":true\"}"));
    CHECK(!jsonBool("{\"x\":{\"reboot\":true},\"y\":\"\\\"reboot\\\":true\"}", "reboot", b));
    CHECK(!jsonInt("{\"cpu_mhz\":1887.5}", "cpu_mhz", n));
    CHECK(!jsonInt("{\"cpu_mhz\":99999999999999999999}", "cpu_mhz", n));
    CHECK(!jsonInt("{\"cpu_mhz\":\"1887\"}", "cpu_mhz", n));
}

int main() {
    char dir[] = "/tmp/swmon-test-XXXXXX";
    if (!mkdtemp(dir)) return 2;
    g_root = dir;
    testPairing();
    testFiles();
    testJson();
    printf(g_failed ? "%d checks failed\n" : "all unit checks passed\n", g_failed);
    return g_failed ? 1 : 0;
}
