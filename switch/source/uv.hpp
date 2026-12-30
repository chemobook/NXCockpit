// Undervolt with a one-boot trial. Voltages live in Horizon OC's hoc.kip and apply at the next boot.
// The trial values are written, the console is restarted, and swmon puts the old values back on the
// card as soon as it starts. So the new voltages run for this one boot only: a hang, a crash or a
// restart brings the old ones back. "Keep" writes the trial values again, for good.
#pragma once
#include <cstdint>
#include <string>

class JsonW;

namespace uv {
void boot(bool mayRestore);                  // call every few hundred ms until it returns for good
bool bootDone();
const char* trialState();                    // "armed", "running" or nullptr
void json(JsonW& j, int autostart);          // the whole GET /api/v1/uv answer
// Each returns "" on success, else an error code; msg gets the explanation.
std::string tryValues(const std::string& body, int autostart, std::string& msg);
std::string keep(std::string& msg);
std::string cancel(std::string& msg);
}
