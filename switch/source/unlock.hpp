// Get past Horizon's lock screen after a start: a docked console that stays on it goes back to sleep
// and drops off the network. Only HOME is pressed: it does nothing on the lock screen or the HOME menu
// except count as a press, while A could start a game.
#pragma once
#include <cstdint>

namespace unlock {
bool enabled();           // the owner's switch: every start
bool setEnabled(bool on);
void armOnce();           // the next start only, whatever the switch says (restart asked over Wi-Fi)
void begin(bool trial);   // once, when swmon starts; trial: an undervolt trial is under way
void step();              // from the server loop
bool active();            // presses are still to come
void cancel();            // sleep or shutdown: let the controller go
}
