#pragma once
// FitShow "SW" Bluetooth modules (names such as SW5101CAI-2082; Freqchip chip, service FFE0: write FFE1, notify FFE4).
// The same frames as other FitShow treadmills, but:
//  - workout values only come when the bridge has registered as a user BEFORE the belt starts;
//  - time is sent as minutes and seconds, energy and steps with the high byte first, and distance only per 100 m;
//  - their FTMS service exists, but sends zeros.
// Layout and sequence follow measurements on a SW5101CAI-2082 published by GitHub user ilsalgo (test_fitshow has some of
// the frames). Plain C++, unit-tested.
#include <stddef.h>
#include <stdint.h>

#include <initializer_list>

#include "fitshow.h"

namespace fitshow {

// "SW" + 12 more characters. Enough next to service FFE0; strict = also the pattern of the known ones (SW, 4 digits,
// letters, '-', 4 digits), to pick a treadmill by its name alone.
bool isSwName(const char* name, bool strict);

// 53 00: the user data in front of a start, for the same user as the registration.
constexpr uint8_t kSwUser[8] = {CMD_CONTROL, 0x00, 0xAA, 0x13, 0x5A, 0x19, 0x4B, 0xAF};

class SwModule {
 public:
  // A new connection: register again. The distance is kept, for a workout that went on meanwhile.
  void connected() { sent_ = confirmed_ = 0, txAt_ = 0, pollNext_ = false; }

  // What to send now, as a payload (at most 8 bytes); 0 = nothing yet. state: from the last status, 0 when there is no
  // recent one. Registers while the belt stands still, confirms when it starts, and asks for the status in between.
  size_t next(uint32_t nowMs, uint8_t state, uint8_t* payload);
  bool registered() const { return sent_ >= kHellos + kRegisters; }  // a start now gives values

  // s, as read by parseStatus from the same frame, gets the values of these modules. Distance: from the speed.
  void apply(const uint8_t* frame, size_t len, uint32_t nowMs, Status& s);

 private:
  static constexpr uint8_t kHellos = 2, kRegisters = 14;  // as often as the module's own app does
  uint32_t txAt_ = 0, statusAt_ = 0;
  uint8_t sent_ = 0, confirmed_ = 0;
  bool pollNext_ = false, counting_ = false;
  uint16_t seconds_ = 0;
  float meters_ = 0;
};

}  // namespace fitshow
