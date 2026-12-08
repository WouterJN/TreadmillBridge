#pragma once
// KingSmith WalkingPad protocol (older models: A1, R1, P1, C1 …; newer models speak FTMS and need none of this).
// Service 0xFE00: notify FE01 (pad -> bridge), write FE02 (bridge -> pad).
//
// Command: F7 A2 <cmd> <value> <crc> FD          crc = sum of the bytes between F7 and crc, mod 256
//   00 00 ask status · 01 <km/h x10> speed (0 = stop) · 02 <mode> 0 auto / 1 manual / 2 standby · 04 01 start belt
// Status:  F8 A2 <belt> <km/h x10> <mode> <time s, 3 bytes> <distance 10 m, 3 bytes> <steps, 3 bytes>
//          <app speed> <?> <button> <?> <crc> FD   (multi-byte values big-endian)
// The pad ignores commands that come too fast: keep at least kCommandGapMs between writes.
// Pure C++, unit-tested on the laptop.
#include <stddef.h>
#include <stdint.h>

namespace walkingpad {

constexpr uint16_t kService = 0xFE00;
constexpr uint16_t kNotify = 0xFE01;
constexpr uint16_t kWrite = 0xFE02;
constexpr uint32_t kCommandGapMs = 700;

enum Cmd : uint8_t { CMD_STATUS = 0x00, CMD_SPEED = 0x01, CMD_MODE = 0x02, CMD_START = 0x04 };
enum Mode : uint8_t { MODE_AUTO = 0, MODE_MANUAL = 1, MODE_STANDBY = 2 };
// Belt states seen in the field: 0 stopped, 1 running, 5 standby, 9 starting (countdown).
enum Belt : uint8_t { BELT_STOPPED = 0, BELT_RUNNING = 1, BELT_STANDBY = 5, BELT_STARTING = 9 };

struct Status {
  uint8_t belt = 0;
  uint8_t speed10 = 0;  // km/h x 10
  uint8_t mode = 0;
  uint32_t seconds = 0;
  uint32_t distanceM = 0;
  uint32_t steps = 0;
  bool running() const { return belt == BELT_RUNNING || speed10 > 0; }
  bool starting() const { return belt == BELT_STARTING; }
};

// Builds a 6-byte command into out. Returns 6.
size_t buildCommand(uint8_t cmd, uint8_t value, uint8_t* out);

// True for a valid current-status message (F8 A2 …, checksum and end byte checked).
bool parseStatus(const uint8_t* d, size_t len, Status& out);

// Recognises a WalkingPad by its advertised name ("WalkingPad", "KS-…").
bool isWalkingPadName(const char* name);

}  // namespace walkingpad
