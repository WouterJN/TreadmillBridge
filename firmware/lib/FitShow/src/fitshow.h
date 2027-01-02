#pragma once
// FitShow treadmill BLE protocol: framing, checksum and status decoding.
// Plain C++ (no Arduino), so it can be unit-tested on a laptop.
// See docs/fitshow-protocol.md. Frame: 02 | payload | XOR(payload) | 03

#include <stddef.h>
#include <stdint.h>

namespace fitshow {

constexpr uint8_t kStx = 0x02;
constexpr uint8_t kEtx = 0x03;
constexpr size_t kMaxPayload = 25;
constexpr size_t kMaxFrame = kMaxPayload + 3;  // STX + payload + checksum + ETX

// Command bytes (first payload byte)
constexpr uint8_t CMD_INFO = 0x50;
constexpr uint8_t CMD_STATUS = 0x51;
constexpr uint8_t CMD_DATA = 0x52;
constexpr uint8_t CMD_CONTROL = 0x53;  // moves the belt: start / speed / incline / stop
// 53 <sub>: as the FitShow app 5.6 sends them (53 00 user data, 53 02 speed+incline)
constexpr uint8_t CTRL_START = 0x01;   // also resumes after a pause (the counters continue)
constexpr uint8_t CTRL_STOP = 0x03;    // ends the workout (the counters reset)
constexpr uint8_t CTRL_PAUSE = 0x0A;   // belt stops, the workout can be resumed with CTRL_START (send it once)
constexpr uint8_t STATE_STOPPING = 4;  // 0x51 state while the belt slows down, after a stop and after a pause
constexpr uint8_t STATE_PAUSED = 10;   // 0x51 state while paused
constexpr uint8_t CMD_KEY = 0x54;

// Sub-commands of CMD_INFO
constexpr uint8_t INFO_MODEL = 0x00;
constexpr uint8_t INFO_DATE = 0x01;
constexpr uint8_t INFO_SPEED = 0x02;
constexpr uint8_t INFO_INCLINE = 0x03;
constexpr uint8_t INFO_TOTAL = 0x04;

// XOR of all payload bytes.
uint8_t checksum(const uint8_t* payload, size_t len);

// Wraps payload into a frame. Returns frame length, or 0 if it does not fit.
size_t buildFrame(const uint8_t* payload, size_t len, uint8_t* out, size_t cap);

// True if f is one complete frame with correct markers and checksum.
bool isValidFrame(const uint8_t* f, size_t len);

// Commands that only read data. Anything else (control, key) can move the belt.
bool isReadOnlyCommand(uint8_t cmd);

struct Status {
  uint8_t state = 0;        // see stateName()
  bool hasMetrics = false;  // false for short replies (e.g. when idle)
  uint8_t speedRaw = 0;     // km/h x 10 (unverified on our treadmill)
  int8_t incline = 0;
  uint16_t seconds = 0;
  uint16_t distanceRaw = 0;  // unit not yet confirmed
  uint16_t kcal = 0;
  uint16_t steps = 0;
  uint8_t heartRate = 0;
  bool hasCode = false;      // short frame with one extra byte (02 51 <state> <code> cs 03)
  uint8_t code = 0;          // error code (state 5) / safety-or-sleep detail (state 6); UNVERIFIED
  float speedKmh() const { return speedRaw / 10.0f; }
};

// Decodes a validated 0x51 status frame. Byte positions confirmed with a real treadmill.
bool parseStatus(const uint8_t* f, size_t len, Status& out);

// Sets the heart rate in a 0x51 status frame that carries metrics (fixes the checksum). False if it has none.
bool setStatusHeartRate(uint8_t* f, size_t len, uint8_t bpm);

// Sets the incline in a 0x51 status frame that carries metrics (fixes the checksum). False if it has none.
bool setStatusIncline(uint8_t* f, size_t len, int8_t incline);

// Sets the incline in a 0x53 02 frame (target speed and incline; fixes the checksum). False if it is another frame.
bool setTargetIncline(uint8_t* f, size_t len, int8_t incline);

const char* stateName(uint8_t state);

// Re-assembles frames from BLE notifications (a frame may arrive split, or
// preceded by noise). Calls handler once per complete, valid frame.
class FrameAssembler {
 public:
  using Handler = void (*)(const uint8_t* frame, size_t len, void* ctx);
  void feed(const uint8_t* data, size_t len, Handler handler, void* ctx);
  void reset() { len_ = 0; }

 private:
  bool cutStatus() const;
  uint8_t buf_[kMaxFrame] = {};
  size_t len_ = 0;
};

// "02 51 51 03". Returns characters written (excluding NUL).
size_t toHex(const uint8_t* data, size_t len, char* out, size_t cap);

// Parses "02 51 51 03", "02:51", "025151" ... Returns byte count, 0 on error.
size_t parseHex(const char* s, uint8_t* out, size_t cap);

}  // namespace fitshow
