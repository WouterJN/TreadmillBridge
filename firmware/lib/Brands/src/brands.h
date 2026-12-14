#pragma once
// Treadmills with their own (non-FitShow, non-FTMS) Bluetooth protocol. The bridge translates its FitShow control
// (start, speed/incline, pause, stop from control.cpp, with all its limits) into these commands.
//
// PitPat family (PitPat app: DeerRun, Superun and other walking pads):
//   status request  6A 05 FD F8 43, on some models wrapped as 4D 00 <counter> 05 6A 05 FD F8 43
//   status          68 <len> … <xor> 43 (in a notification, possibly after a 4-byte 4D 00 <counter> <len> header)
//                   big-endian: [3..4] speed 0.001 km/h, [7..10] distance m, [11] incline, [13] heart rate,
//                   [14..17] steps, [18..19] kcal, [20..23] time (ms from firmware 20 on, else s), [25] firmware,
//                   [26] flags (bits 3-4: 11 starting, 01 running, 10 paused, 00 stopped);
//                   xor = byte 1 ^ … ^ byte len-3
//   command        6A 17 00 00 00 00 <speed BE 0.001 km/h> <ramp s: 1 start, 5 change> <incline> <weight kg> 00
//                  <cmd: 4 start/set, 2 pause, 0 stop; +08 = mph> <user id, 8 bytes> <xor of bytes 1..20> 43,
//                  wrapped like the status request on the models that use the 4D header
//   service/characteristics differ per model: FF00 (write FF01, notify FF02); FFF0, FFFF and FBA0 (write FFF1,
//   notify FFF2 —
//   the reverse of FitShow), FBA0, FFFF.
// Sperax RM-01 / RM-02 (WiLink module):
// service FFF0, notify FFF1, write FFF2 (the same characteristics as FitShow: told apart by the frames).
//   frame  F5 <wire len> 00 <cmd> <data> <crc lo> <crc hi> FA; bytes >= F0 after the length go as F0 0x;
//          crc16 (init FFFF, reflected poly A327) over F5 <unstuffed len> 00 <cmd> <data>
//   00 = keep-alive (the pad drops idle links), 15 01 <km/h x10> 00 = run at speed (also starts the belt, at its own
//   default speed: the wanted speed is sent again once it runs), 15 00 00 00 = stop (sent twice: one can get lost),
//   19 = status request / telemetry:
//   d[2] state (00/02 idle, 10 running, 0F stopping, 11-13 countdown), d[5..6] s, d[7..8] distance 10 m,
//   d[9..10] kcal, d[11..12] steps, d[13] speed 0.1 km/h (big-endian)
// Domyos (Decathlon, non-FTMS models): service 49535343-FE7D-4AE5-8FA9-9FAFD205E455, write 49535343-8841-…,
//   notify 49535343-1E4D-…. Poll F0 AC 9C (the "no-op" the console expects; checksum = byte sum). Status = 26 bytes
//   F0 BC … (or F0 DB …), sometimes split 20 + 6: [2..3] incline (x - 1000) / 10 %, [7] speed 0.1 km/h,
//   [10..11] kcal, [12..13] distance 0.1 km, [18] heart rate. No elapsed time: the bridge counts it.
//   Commands end with a checksum = sum of the bytes before it: stop F0 C8 00 B8; speed + incline = 23 bytes
//   F0 AD FF FF <speed BE 0.1 km/h> FF x7 <incline BE 0.1 %> FF x7 <sum> (written as 20 + 3 bytes); start = a fixed
//   wake-up sequence, the speed, and a display/start sequence (startSequence()).
// Pure C++, unit-tested on the laptop.
#include <stddef.h>
#include <stdint.h>

namespace brands {

struct Reading {
  uint8_t state = 0;     // 0 idle/stopped, 2 starting, 3 running, 10 paused (FitShow state numbers)
  uint16_t speed100 = 0; // km/h x 100
  int8_t incline = 0;
  uint32_t seconds = 0, distM = 0, kcal = 0, steps = 0;
  uint8_t hr = 0;
  uint16_t maxSpeed100 = 0;  // the treadmill's own top speed, if it tells (0 = unknown)
  uint8_t maxIncline = 0;
};

// One write to the treadmill; gapMs = wait before the next one.
struct Write {
  uint8_t len;
  uint8_t data[24];
  uint16_t gapMs;
};

namespace pitpat {
constexpr uint8_t kStart = 0x68, kEnd = 0x43;
// The status request; framed = with the 4D 00 <counter> <len> wrapper. Returns its length (5 or 9).
size_t statusRequest(bool framed, uint8_t counter, uint8_t* out);
// Finds and checks a status frame in a notification. False if there is none (or the checksum fails).
bool parse(const uint8_t* d, size_t n, Reading& out);
bool isName(const char* name);  // "PitPat…", "DeerRun…", "Superun…"
enum Command : uint8_t { CMD_STOP = 0, CMD_PAUSE = 2, CMD_RUN = 4 };
// The 23-byte command (km/h x100, incline as the treadmill counts it); framed = with the 4D 00 <counter> 17 header.
size_t command(Command cmd, uint16_t speed100, uint8_t incline, bool starting, bool framed, uint8_t counter,
               uint8_t* out);
}  // namespace pitpat

namespace sperax {
uint16_t crc16(const uint8_t* d, size_t n);
// Builds a frame for <cmd><data>. Returns its length (0 if out is too small).
size_t frame(uint8_t cmd, const uint8_t* data, size_t n, uint8_t* out, size_t cap);
// Collects notification bytes into frames (a frame can arrive split over notifications).
class Assembler {
 public:
  // Calls onFrame(cmd, data, len) for each complete frame with a valid CRC.
  template <typename F>
  void feed(const uint8_t* d, size_t n, F onFrame) {
    for (size_t i = 0; i < n; i++) {
      uint8_t b = d[i];
      if (b == 0xF5) { len_ = 0; in_ = true; }
      if (!in_) continue;
      if (len_ < sizeof(buf_)) buf_[len_++] = b;
      else { in_ = false; continue; }
      if (b == 0xFA) {
        in_ = false;
        uint8_t cmd;
        uint8_t data[64];
        size_t dn = 0;
        if (decode(buf_, len_, cmd, data, sizeof(data), dn)) onFrame(cmd, data, dn);
      }
    }
  }
  static bool decode(const uint8_t* wire, size_t n, uint8_t& cmd, uint8_t* data, size_t cap, size_t& dn);

 private:
  uint8_t buf_[160] = {};
  size_t len_ = 0;
  bool in_ = false;
};
bool parseTelemetry(uint8_t cmd, const uint8_t* d, size_t n, Reading& out);
// Speed (km/h x100; 0 = stop) as a frame.
size_t speedFrame(uint16_t speed100, uint8_t* out, size_t cap);
bool isName(const char* name);  // "SPERAX_RM01", "SPERAX_RM-01", "SPERAX_RM-02"
}  // namespace sperax

namespace domyos {
constexpr uint8_t kPoll[] = {0xF0, 0xAC, 0x9C};
// Re-joins a status split over two notifications. Calls parse on complete 26-byte status messages.
class Joiner {
 public:
  // True when d (with an earlier part) made a valid status.
  bool feed(const uint8_t* d, size_t n, Reading& out);

 private:
  uint8_t part_[20] = {};
  bool have_ = false;
};
bool parse(const uint8_t* d, size_t n, Reading& out);
bool isName(const char* name);  // "Domyos…" (not bikes, rowers or ellipticals)
constexpr uint8_t kStop[] = {0xF0, 0xC8, 0x00, 0xB8};
// The 23-byte speed + incline command (km/h x100, incline in %).
void speedIncline(uint16_t speed100, int incline, uint8_t* out23);
// Start: fills up to max writes, returns how many.
size_t startSequence(uint16_t speed100, int incline, Write* out, size_t max);
}  // namespace domyos

// Spirit XT385 / XT485 / XT800 / XT900: service 49535343-FE7D-… (the same module as Domyos: told apart by name).
//   Frames 5B <len> <data> 5D. Poll 5B 04 00 10 4F 4B 5D. Status = 18 bytes: [3..4] seconds, [7..8] kcal x10,
//   [10] speed 0.1 km/h, [11] incline 0.1 %. Speed and incline only by "button" steps (up/down, repeated until the
//   wanted value is reached): XT385 5B 02 F1 02/03 5D (speed), F1 04/05 (incline), each followed by an ack
//   5B 04 00 06 4F 4B 5D; the others 5B 04 00 06 4F 4B 5D (up) / 5B 04 00 32 4F 4B 5D (down), no incline.
//   Start XT385 5B 02 03 04 5D, XT485 5B 02 03 03 5D (twice); stop (both) 5B 02 F1 06 5D (4x). The XT800/XT900
//   have no start/stop command. A connect sequence prepares the console (it must not contain the start).
// Nautilus / Schwinn / Bowflex (Nautilus Inc. module): status only (their speed cannot be set).
//   12-byte status: [3..4] speed 0.01 mph (little-endian), [6] incline; 17-byte status (Bowflex): [14] speed
//   0.1 km/h, [7..8] kcal, [11] incline. Start the run on the console.
namespace spirit {
enum Model : uint8_t { XT385, XT485, XT_OTHER };
bool isName(const char* name, Model& model);
bool parse(const uint8_t* d, size_t n, Reading& out);
constexpr uint8_t kPoll[] = {0x5B, 0x04, 0x00, 0x10, 0x4F, 0x4B, 0x5D};
size_t connectSequence(Model m, Write* out, size_t max);
size_t start(Model m, Write* out, size_t max);  // 0: this model has no start command
size_t stop(Model m, Write* out, size_t max);   // 0: no stop command
// One step up (true) or down; incline steps only on the XT385. Returns the number of writes (0 = not possible).
size_t speedStep(Model m, bool up, Write* out, size_t max);
size_t inclineStep(Model m, bool up, Write* out, size_t max);
}  // namespace spirit

namespace nautilus {
bool isName(const char* name);  // "NAUTILUS T…", "SCHWINN T…", "SCHWINN 570T…", "BOWFLEX T…"
bool parse(const uint8_t* d, size_t n, Reading& out);
}  // namespace nautilus

// Ypoo: FTMS, but its control point only listens after an unlock written to this characteristic of the FTMS service.
namespace ypoo {
constexpr const char* kUnlockChr = "d18d2c10-c44c-11e8-a355-529269fb1459";
constexpr uint8_t kUnlock[] = {0x01, 0x00, 0x02, 0x02, 0x00, 0x05, 0x01, 0x01};
}  // namespace ypoo

// Echelon Stride treadmills: service 0bf669f1-45f2-11e7-9598-0800200c9a66, write …f2, notify …f3 and …f4.
//   Frames F0 <cmd> <len> <data> <sum of all bytes before it>. Connect: F0 A4 00 94, F0 A1 00 91 (4x), F0 A3 00 93,
//   F0 A1 00 91 (Stride 4: a different start of the sequence). Poll F0 A0 01 <counter 1..255> <sum> every 2 s.
//   Speed F0 B2 02 <0.001 km/h BE>, incline F0 B1 01 <%>, start F0 B0 01 01 (+ F0 D0 01 00, F0 D0 01 11), stop
//   F0 B0 01 00. It notifies only on a change: D3 = speed (0.001 km/h, bytes 3..4), D2 = incline (byte 3),
//   D1 = heart rate (byte 11; Stride 4: speed 0.01 km/h in bytes 7..8); D0/D2/D3 are echoed back as an ack.
//   Newer firmware sends a challenge F0 E0 <5 bytes> <sum>: read bytes (4,2), (3,5) and (6) as hex digits and take
//   their leading decimal digits as numbers a, b, c; the answer is F0 E0 00 00 <(a*b) % c as BCD> 00 00 <sum>
//   The bridge answers it but never sends the start by itself.
// Eslinker / "ESANGLINKER" walking pads: service FFF0, write FFF2, notify FFF1 (like FitShow: known by the name).
//   Frames A9 <cmd> <len> <data> <xor of all bytes before it>. ESANGLINKER: a pairing step during connect (the
//   pad asks A9 08 01 FF 5F: answer A9 08 01 <random r> <crc8(r)>; then A9 08 04 <x> …: answer A9 08 04 <4 bytes from
//   two random numbers 1..15, in an order set by x % 6> <crc8 of those 4>; crc8 = poly 07, init 0). Status
//   A9 E0 … (5 bytes): byte 3 = speed 0.1 mph. Speed A9 01 01 <0.1 mph> <xor>, start A9 A3 01 01, stop A9 A3 01 00.
//   Other Eslinker pads (A9 frames of 17 bytes: [14] speed 0.1 km/h, [11] incline, [7..8] kcal): status only,
//   kept awake with A9 A0 03 02 23 00 2B every second.
namespace echelon {
constexpr const char* kService = "0bf669f1-45f2-11e7-9598-0800200c9a66";
constexpr const char* kWrite = "0bf669f2-45f2-11e7-9598-0800200c9a66";
constexpr const char* kNotify1 = "0bf669f3-45f2-11e7-9598-0800200c9a66";
constexpr const char* kNotify2 = "0bf669f4-45f2-11e7-9598-0800200c9a66";
bool isName(const char* name, bool& stride4);  // "ECH-STRIDE…", "ECH-UK-…", "ECH-FR-…", "ECH-SD-SPT…", "STRIDE…"
size_t connectSequence(bool stride4, Write* out, size_t max);
size_t poll(uint8_t counter, uint8_t* out5);
size_t speed(uint16_t speed100, uint8_t* out6);
size_t incline(int pct, uint8_t* out5);
size_t start(bool stride4, Write* out, size_t max);
constexpr uint8_t kStop[] = {0xF0, 0xB0, 0x01, 0x00, 0xA1};
// The answer to an unlock challenge (8 bytes). False if d is no valid challenge.
bool unlockAnswer(const uint8_t* d, size_t n, uint8_t* out8);
// Handles a notification: updates the reading (true if it changed) and fills reply (an ack or the unlock answer).
bool handle(const uint8_t* d, size_t n, bool stride4, Reading& r, uint8_t* reply, size_t& replyLen);
}  // namespace echelon

namespace eslinker {
bool isName(const char* name, bool& esang);  // "ESLINKER…" (status only), "ESANGLINKER…" (esang: with control)
uint8_t crc8(const uint8_t* d, size_t n);
size_t connectSequence(bool esang, Write* out, size_t max);
size_t speed(uint16_t speed100, uint8_t* out5);  // ESANGLINKER, in 0.1 mph
constexpr uint8_t kStart[] = {0xA9, 0xA3, 0x01, 0x01, 0x0A};
constexpr uint8_t kStop[] = {0xA9, 0xA3, 0x01, 0x00, 0x0B};
constexpr uint8_t kKeepAwake[] = {0xA9, 0xA0, 0x03, 0x02, 0x23, 0x00, 0x2B};
// Pairing answers (ESANGLINKER); r, r1, r2 = random (r1, r2 in 1..15).
size_t handshakeAnswer(uint8_t r, uint8_t* out5);
size_t pairAnswer(uint8_t x, uint8_t r1, uint8_t r2, uint8_t* out8);
// Handles a notification. Returns: 0 nothing, 1 reading updated, 2 handshake request, 3 pair request (x = its byte 3).
int handle(const uint8_t* d, size_t n, bool esang, Reading& r, uint8_t& x);
}  // namespace eslinker

// Brands with their own protocol that the bridge recognises but does not read (yet). nullptr if none.
const char* unsupportedBrand(const char* name);

}  // namespace brands
