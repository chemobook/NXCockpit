// Minimal mDNS responder: answers A queries for "switchmon.local" with the console IP.
#pragma once
#include <cstdint>

class Mdns {
public:
    bool open();
    void close();
    bool ready() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    void handle(uint32_t myIp);  // read one packet, answer if it asks for us
private:
    int fd_ = -1;
};
