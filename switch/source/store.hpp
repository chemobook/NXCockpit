// SD card files: paired clients, backups, golden snapshots.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Client { std::string token, name; uint64_t addedMs = 0; };

std::string sdPath(const std::string& p);  // adds the platform SD root
bool mkdirs(const std::string& sdRelDir);
bool writeFile(const std::string& sdRel, const std::string& data);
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
    struct Pending { std::string id, name, token; uint64_t startMs; bool approved; };
    std::string start(const std::string& name);  // returns pair_id
    const Pending* find(const std::string& id) const;
    void tick(uint64_t monoMs, bool comboPressed);  // approves the newest pending on combo
    bool watching() const;

private:
    std::vector<Client> clients_;
    std::vector<Pending> pending_;
    void save() const;
};
