#pragma once
// The bridge's Bluetooth advertisement: the treadmill's own (without its name), so apps take the bridge for it, plus
// what the treadmill lacks. Two parts of 31 bytes: the advertisement itself, and the scan response behind it.
#include <stddef.h>
#include <stdint.h>

namespace bridge {

struct Advert {
  static constexpr size_t kMax = 31;
  uint8_t main[kMax] = {}, scan[kMax] = {};
  size_t mainLen = 0, scanLen = 0;
  bool footpodInMain = false;
  size_t nameRoom() const { return kMax - scanLen > 2 ? kMax - scanLen - 2 : 0; }  // for a name in the scan response
};

// raw: the treadmill's advertisement as scanned (its scan response may follow). FTMS (0x1826) is added when the treadmill
// does not announce it: FTMS apps look for that. footpod: also announce Running Speed and Cadence (0x1814) and the
// appearance of a running sensor. Several sports watches look for these in the advertisement itself, so when it is full
// the FTMS service data moves to the scan response.
Advert buildAdvert(const uint8_t* raw, size_t len, bool footpod);

}  // namespace bridge
