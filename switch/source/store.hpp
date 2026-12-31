// SD card files: paired clients, backups, golden snapshots.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Client { std::string token, name; uint64_t addedMs = 0; };

std::string sdPath(const std::string& p);  // adds the platform SD root
bool mkdirs(const std::string& sdRelDir);
bool writeFile(const std::string& sdRel, const std::string& data);  // keeps the old file until the new one is in place
void recoverFile(const std::string& sdRel);  // call before reading: finishes a write cut off by power loss
void removeFile(const std::string& sdRel);   // use instead of remove(), so recoverFile cannot bring it back
bool copyFile(const std::string& fromSdRel, const std::string& toSdRel);
bool fileExists(const std::string& sdRel);
std::vector<std::string> listDir(const std::string& sdRelDir);
std::string stamp(uint64_t epochMs);  // 20261222-213000

class Pairing {
public:
    void load();
    bool valid(const std::string& token) const;
    std::string add(const std::string& name);  // returns new token
    bool remove(const std::string& token);
    const std::vector<Client>& clients() const { return clients_; }

    // pending requests, confirmed by a button combo on the console
    // The buttons cannot say which request they mean, so a request that overlaps one from another
    // client is "contested" and can never be approved: a stranger can spoil a pairing, not take it.
    struct Pending { std::string id, name, token, source; uint32_t peer; uint64_t startMs; bool approved, contested; };
    // source tells clients apart (address and web origin), peer is the address that may read the token
    std::string start(const std::string& name, const std::string& source, uint32_t peer);  // returns pair_id
    const Pending* find(const std::string& id, uint32_t peer) const;
    void tick(uint64_t monoMs, bool comboPressed);  // approves the one uncontested request on combo
    bool watching() const;

private:
    std::vector<Client> clients_;
    std::vector<Pending> pending_;
    void save() const;
};
