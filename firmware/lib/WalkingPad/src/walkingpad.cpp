#include "walkingpad.h"

#include <string.h>

namespace walkingpad {

static uint8_t crc(const uint8_t* d, size_t from, size_t to) {  // sum of d[from..to)
  uint8_t s = 0;
  for (size_t i = from; i < to; i++) s += d[i];
  return s;
}

static uint32_t be24(const uint8_t* p) { return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]; }

size_t buildCommand(uint8_t cmd, uint8_t value, uint8_t* out) {
  out[0] = 0xF7;
  out[1] = 0xA2;
  out[2] = cmd;
  out[3] = value;
  out[4] = crc(out, 1, 4);
  out[5] = 0xFD;
  return 6;
}

bool parseStatus(const uint8_t* d, size_t len, Status& out) {
  if (len < 17 || d[0] != 0xF8 || d[1] != 0xA2 || d[len - 1] != 0xFD) return false;
  if (crc(d, 1, len - 2) != d[len - 2]) return false;
  out = Status{};
  out.belt = d[2];
  out.speed10 = d[3];
  out.mode = d[4];
  out.seconds = be24(d + 5);
  out.distanceM = be24(d + 8) * 10;
  out.steps = be24(d + 11);
  return true;
}

bool isWalkingPadName(const char* name) {
  if (!name || !*name) return false;
  if (!strncmp(name, "KS-", 3)) return true;
  // "WalkingPad", "walkingpad A1" …
  const char* w = "walkingpad";
  for (const char* p = name; *p; p++) {
    size_t i = 0;
    while (w[i] && p[i] && (p[i] | 0x20) == w[i]) i++;
    if (!w[i]) return true;
  }
  return false;
}

}  // namespace walkingpad
