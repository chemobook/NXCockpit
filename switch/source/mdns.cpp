#include "mdns.hpp"
#include "core.hpp"
#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

static const char* kHost = "switchmon";
static const uint16_t kPort = 5353;

bool Mdns::open() {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(kPort); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (sockaddr*)&a, sizeof a) < 0) { ::close(fd); return false; }
    ip_mreq m{};
    m.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
    m.imr_interface.s_addr = htonl(INADDR_ANY);
    if (setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m) < 0) {
        platLog("mdns: multicast join failed, switchmon.local will not work (IP still works)");
        ::close(fd); return false;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    fd_ = fd;
    platLog("mdns: answering %s.local", kHost);
    return true;
}

void Mdns::close() { if (fd_ >= 0) ::close(fd_); fd_ = -1; }

// Reads a DNS name at p into out ("a.b.c"), following compression pointers. Returns bytes used at p.
static int readName(const uint8_t* pkt, int len, int p, char* out, int outLen) {
    int used = -1, o = 0, jumps = 0;
    while (p < len) {
        uint8_t l = pkt[p];
        if (l == 0) { if (used < 0) used = p + 1; break; }
        if ((l & 0xC0) == 0xC0) {
            if (p + 1 >= len || ++jumps > 8) return -1;
            if (used < 0) used = p + 2;
            p = ((l & 0x3F) << 8) | pkt[p + 1];
            continue;
        }
        if (p + 1 + l > len || o + l + 2 > outLen) return -1;
        if (o) out[o++] = '.';
        memcpy(out + o, pkt + p + 1, l); o += l;
        p += 1 + l;
    }
    out[o] = 0;
    return used;
}

void Mdns::handle(uint32_t myIp) {
    uint8_t pkt[512];
    sockaddr_in from{};
    socklen_t fl = sizeof from;
    int len = recvfrom(fd_, pkt, sizeof pkt, 0, (sockaddr*)&from, &fl);
    if (len < 12 || !myIp) return;
    uint16_t flags = pkt[2] << 8 | pkt[3], qd = pkt[4] << 8 | pkt[5];
    if (flags & 0x8000) return;  // a response, not a query
    int p = 12;
    for (int q = 0; q < qd && p < len; q++) {
        char name[256];
        int used = readName(pkt, len, p, name, sizeof name);
        if (used < 0 || used + 4 > len) return;
        uint16_t type = pkt[used] << 8 | pkt[used + 1], cls = pkt[used + 2] << 8 | pkt[used + 3];
        p = used + 4;
        char want[64];
        snprintf(want, sizeof want, "%s.local", kHost);
        if (strcasecmp(name, want) != 0 || (type != 1 && type != 255)) continue;

        bool unicast = (cls & 0x8000) || ntohs(from.sin_port) != kPort;
        uint8_t r[128];
        int o = 0;
        r[o++] = unicast ? pkt[0] : 0; r[o++] = unicast ? pkt[1] : 0;  // id
        r[o++] = 0x84; r[o++] = 0x00;                                  // response, authoritative
        r[o++] = 0; r[o++] = 0; r[o++] = 0; r[o++] = 1; r[o++] = 0; r[o++] = 0; r[o++] = 0; r[o++] = 0;
        size_t hl = strlen(kHost);
        r[o++] = (uint8_t)hl; memcpy(r + o, kHost, hl); o += hl;
        r[o++] = 5; memcpy(r + o, "local", 5); o += 5; r[o++] = 0;
        r[o++] = 0; r[o++] = 1;          // type A
        r[o++] = 0x80; r[o++] = 1;       // class IN, cache flush
        r[o++] = 0; r[o++] = 0; r[o++] = 0; r[o++] = 120;  // ttl 120 s
        r[o++] = 0; r[o++] = 4;
        memcpy(r + o, &myIp, 4); o += 4;  // already network order
        sockaddr_in to{};
        to.sin_family = AF_INET;
        if (unicast) to = from;
        else { to.sin_port = htons(kPort); to.sin_addr.s_addr = inet_addr("224.0.0.251"); }
        sendto(fd_, r, o, 0, (sockaddr*)&to, sizeof to);
        return;
    }
}
