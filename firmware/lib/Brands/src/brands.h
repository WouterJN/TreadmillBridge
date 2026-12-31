#pragma once
// Treadmills with their own (non-FitShow, non-FTMS) Bluetooth protocol. Pure C++ (no Arduino), unit-tested in
// test/test_brands and fuzzed (fuzz/fuzz_brands.cpp). Per brand: how to recognise it (isName), how to read its
// status into a Reading (parse...), and how to build its commands. The bridge (treadmill.cpp) turns a Reading into
// a FitShow status and translates its FitShow control (start, speed/incline, pause, stop from control.cpp, with all
// its limits) into these commands. Some brands are status only: they are run from their console.
//
// PitPat family (PitPat app: DeerRun, Superun and other walking pads):
//   status request  6A 05 FD F8 43, on some models wrapped as 4D 00 <counter> 05 6A 05 FD F8 43
//   status          68 (or 67, 66) <len> … <xor> 43 (in a notification, possibly after a 4-byte 4D 00 <counter> <len> header)
//                   big-endian: [3..4] speed 0.001 km/h, [7..10] distance m, [11] incline, [13] heart rate,
//                   [14..17] steps (the 65-byte 67 status: [43..44]), [18..19] kcal, [20..23] time (ms from firmware 20 on, else s), [25] firmware,
//                   [26] flags (bits 3-4: 11 starting, 01 running, 10 paused, 00 stopped);
//                   xor = byte 1 ^ … ^ byte len-3
//   command        6A 17 00 00 00 00 <speed BE 0.001 km/h> <ramp s: 1 start, 5 change> <incline> <weight kg> 00
//                  <cmd: 4 start/set, 2 pause, 0 stop; +08 = mph> <user id, 8 bytes> <xor of bytes 1..20> 43,
//                  wrapped like the status request on the models that use the 4D header
//   service/characteristics differ per model: FF00 (write FF01, notify FF02); FFF0 (by name only) and FFFF
//   (write FFF1, notify FFF2: the reverse of FitShow; FFFF also with FF01/FF02), FBA0 (write FBA1, notify FBA2; or
//   FFF1/FFF2). All but FBA0 want the 4D header.
//   without a connection the belt keeps running at the same speed
// Sperax RM-01 / RM-02 (WiLink module):
//   service FFF0, notify FFF1, write FFF2 (the same characteristics as FitShow: told apart by the name).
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
// The longest one is a framed PitPat command, 27 bytes (test_brands checks that every command fits).
struct Write {
  uint8_t len;
  uint8_t data[32];
  uint16_t gapMs;
};

namespace pitpat {
constexpr uint8_t kStart = 0x68, kEnd = 0x43;
constexpr uint8_t kStartLong = 0x67;   // 65-byte status with the same offsets (DeerRun BA16-B)
constexpr uint8_t kStartShort = 0x66;  // 53 bytes, same offsets: sent every second without a request (firmware 37)
// The status request; framed = with the 4D 00 <counter> <len> wrapper. Returns its length (5 or 9).
size_t statusRequest(bool framed, uint8_t counter, uint8_t* out);
// Finds and checks a status frame in a notification. False if there is none (or the checksum fails). start: its first byte.
bool parse(const uint8_t* d, size_t n, Reading& out, uint8_t* start = nullptr);
// Some status frames carry the serial number of the treadmill as text (from byte 32): made ** for logs and reports.
void hideSerial(uint8_t* d, size_t n);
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
// Nautilus / Schwinn / older Bowflex (Nautilus Inc. module): status only (their speed cannot be set). Bowflex T-series
// with start/stop: namespace bowflex below (the bridge tries that first and falls back to this).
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

// Bowflex T-series (same module family as Nautilus, other layouts): the service found tells the model. Status 20 bytes
// (T8J: 12): speed mph x100 LE, incline in whole steps. Start/stop commands, no speed command. Write 1717B3C0.
namespace bowflex {
enum Kind : uint8_t { T216, T128, T6, BTX116, T8J };
constexpr const char* kServices[] = {"edff9e80-cad7-11e5-ab63-0002a5d5c51b", "b1216c2e-464e-4c46-b2b4-0b5c8eb23dae",
                                     "15b7bf49-1693-481e-b877-69d33ce6bafa", "b5c78780-cad7-11e5-b9f8-0002a5d5c51b",
                                     "ebbe6870-d00a-4bf4-bb79-63b35bf4c6b5"};
constexpr const char* kStatusChr = "a46a4a80-9803-11e3-8f3c-0002a5d5c51b";  // T216/T128/T6: speed only here
bool isName(const char* name);  // "BOWFLEX T…"
// fromStatusChr: the notification came from kStatusChr. T128: incline comes on the others.
bool parse(Kind k, bool fromStatusChr, const uint8_t* d, size_t n, Reading& out);
size_t initSequence(Write* out, size_t max);
constexpr uint8_t kStart[] = {0x07, 0x06, 0xCF, 0x00, 0x1F, 0x05, 0x00};
constexpr uint8_t kStop[] = {0x0A, 0x08, 0x7A, 0x00, 0x19, 0x28, 0x01, 0x32, 0x00, 0x00};
}  // namespace bowflex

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

// Sperax P3 Max (the same WiLink frames as the RM-01, with incline): 01 = hello once after connecting, 19 = status
//   request (also the keep-alive), 15 <state> <km/h x10> <incline 0..10> = belt (state 01 run, 02 stop as its app
//   sends it). Status 19: d[2] state (10 running, 0F slowing down, 01 stopped, 00 idle), d[6..7] s, d[8..9] distance
//   10 m, d[12] steps, d[13] speed 0.1 km/h, d[14] incline (little-endian). Top speed 12 km/h, incline 0-10.
namespace sperax {
bool isP3Name(const char* name);  // "SPERAX_P3…"
bool parseP3(uint8_t cmd, const uint8_t* d, size_t n, Reading& out);
size_t runFrame(uint8_t state, uint16_t speed100, int incline, uint8_t* out, size_t cap);
}  // namespace sperax

// Merach (T-25B and other walking pads): FTMS for the data, but its FTMS control point does not drive the belt.
//   Control goes to FFF2 in service 7905f431-b5ce-4e99-a40f-4b1e122d00d0 as FitShow frames 02 <payload> <xor> 03:
//   53 02 <speed 0.1 mph> <incline %> (write with response), 53 01 start, 53 03 stop, 51 = keep-alive every second.
namespace merach {
constexpr const char* kService = "7905f431-b5ce-4e99-a40f-4b1e122d00d0";
constexpr uint16_t kWrite = 0xFFF2;
size_t frame(const uint8_t* payload, size_t n, uint8_t* out, size_t cap);
size_t speedIncline(uint16_t speed100, int incline, uint8_t* out7);  // speed sent in 0.1 mph (0.6-4.0 mph)
constexpr uint8_t kPoll[] = {0x02, 0x51, 0x51, 0x03};
constexpr uint8_t kStart[] = {0x02, 0x53, 0x01, 0x52, 0x03};
constexpr uint8_t kStop[] = {0x02, 0x53, 0x03, 0x50, 0x03};
}  // namespace merach

// RZ_TreadMil (HMS consoles): service FFF0, notify FFF1, write FFF2 (like FitShow: known by the name).
//   Command FB <3+n> <group> <type> 01 <data> <sum of len..data> FC: start A2 01, stop A2 04, speed + incline
//   A1 02 <0.1 km/h, 10..220> <incline 0..22> 00 00 (both always apply). Status FD <len> A1 <state> … <sum> FE every
//   1.3 s by itself: 7 bytes (idle / starting) or 18: [3] state (0 idle, 1 starting, 2 running, 4 stopping,
//   5 stopped), [5] speed 0.1 km/h, [6] incline, [8] hours?, [9] min, [10] s, [11..12] 10 m, [13..14] 0.1 kcal, [15] hr.
namespace rz {
bool isName(const char* name);  // "RZ_TreadMil"
size_t command(uint8_t group, uint8_t type, const uint8_t* data, size_t n, uint8_t* out, size_t cap);
size_t start(uint8_t* out, size_t cap);
size_t stop(uint8_t* out, size_t cap);
size_t speedIncline(uint16_t speed100, int incline, uint8_t* out, size_t cap);
bool parse(const uint8_t* d, size_t n, Reading& out);
}  // namespace rz

// FITIME / GFit family (LJJ / LIJIUJIA, Abonow; Cultsport, Fitkit, Voit, RunnerT). One maker's protocol in two
// variants, both woken with the single byte 88 (else they drop the link) and sharing the 7-byte "controller" frame
//   <cmd> <a> <b> 00 00 <((cmd + a) ^ b) + 37> <((cmd ^ a) + b) + 2>.
//   GFit: write 88 to e54eaa55-…, status on e54eaa56-… (12 bytes, each one encoded: x -> ((x - 37) ^ 2) - 38):
//     [1] speed 0.1 km/h, [2..3] s, [4..5] distance 10 m, [6..7] kcal, [8] hr, [9] incline (big-endian);
//     commands on e54eaa57-…: controller 1 start, 2 stop, 3 speed (a = 0.1 km/h), 4 incline (b), 5 pause.
//   HNK (the "LJJ-sports" device next to the FTMS one, whose control point is locked): service FFB0, notify FFB1,
//     write FFB2 without response. 88, then controller 7 = ready (again every 45 s as keep-alive). Belt frames
//     FA EF 11 00 <incline> 00 <0.1 km/h> 11 <incline + speed + 34>; start FA EF 11 00 00 00 00 F3 04,
//     stop FA EF 11 00 00 00 00 F4 05. Status FA EF <type>: 91 [6] = F3 running; 92 [4] incline, [6] speed 0.1 km/h;
//     95 [3..4] s, [5..6] distance 10 m, [8] kcal.
namespace fitime {
constexpr const char* kGfitKeep = "e54eaa55-371b-476c-99a3-74d267e3edae";
constexpr const char* kGfitNotify = "e54eaa56-371b-476c-99a3-74d267e3edae";
constexpr const char* kGfitWrite = "e54eaa57-371b-476c-99a3-74d267e3edae";
constexpr uint8_t kWake = 0x88;
size_t controller(uint8_t cmd, uint8_t a, uint8_t b, uint8_t* out7);
bool parseGfit(const uint8_t* d, size_t n, Reading& out);
bool isHnkName(const char* name);  // "LJJ-sports"
size_t hnkSpeed(uint16_t speed100, int incline, uint8_t* out9);
constexpr uint8_t kHnkStart[] = {0xFA, 0xEF, 0x11, 0x00, 0x00, 0x00, 0x00, 0xF3, 0x04};
constexpr uint8_t kHnkStop[] = {0xFA, 0xEF, 0x11, 0x00, 0x00, 0x00, 0x00, 0xF4, 0x05};
// One HNK notification into the running reading; true if it changed something.
bool parseHnk(const uint8_t* d, size_t n, Reading& r);
}  // namespace fitime

// Sole (F63, F65, F80, F85, F89, S77, TT8, ST90, …) and other Dyaco consoles (Xterra, Fuel): the Spirit module
//   (service 49535343-FE7D-…), frames 5B <n> <n bytes> 5D. First F0 = device info (reply [1] model, [3] units
//   0 metric / 1 imperial, [4] max speed, [5] min speed x10, [6] max incline). Every message from the treadmill
//   must be acknowledged with 5B 04 00 <type> 4F 4B 5D, except 03 (workout mode: echoed back) and acks themselves.
//   06 = workout data: [1] min, [2] s, [3..4] distance x100 (km or miles), [5..6] kcal, [7] hr, [8] speed x10, [9]
//   incline; 11 = speed, 12 = incline; 03 = mode (01 idle, 02 start, 04 running, 06 paused, 07 done).
//   Start: user profile 07, program 08 (manual), target 04, then 02 02 (start). Speed by steps F1 02 (up) /
//   F1 03 (down), stop F1 06. The incline is read only.
namespace sole {
bool isName(const char* name);
size_t frame(const uint8_t* data, size_t n, uint8_t* out, size_t cap);
struct Info {
  bool have = false, imperial = false;
  uint8_t model = 0, maxSpeed10 = 0, maxIncline = 0;
  uint8_t mode = 0;  // last workout mode (0 = none yet)
};
constexpr uint8_t kDeviceInfo[] = {0x5B, 0x01, 0xF0, 0x5D};
// Handles one frame from the treadmill: reply (at least 16 bytes) = what to send back (ack or echo; may be empty). Returns 1 if the
// reading changed, 2 for device info, else 0.
int handle(const uint8_t* d, size_t n, Reading& r, Info& info, uint8_t* reply, size_t& replyLen);
size_t startSequence(Write* out, size_t max);
size_t step(bool up, uint8_t* out5);  // one speed step
constexpr uint8_t kStop[] = {0x5B, 0x02, 0xF1, 0x06, 0x5D};
}  // namespace sole

// KingSmith "0x1234" (KS-C2, G1, G1 Pro, MX16, X21, K12 Pro, KS-K9): service 1234, write FED7 (without
//   response), notify FED8. Text lines ("props CurrentSpeed 3.2") in base64 with KingSmith's own alphabet, ended by
//   \r, split into 20-byte writes. Connect: shake, time_posix <s>, version, servers getProp 1 3 7 8 9 16 17 18 19 21
//   22 23 24 13 15, props user_id <any number>, get_pk, props ControlMode 1, servers getProp 1 9 15 2 10 11 12 13
//   14 (live data). Start: props ControlMode 1 + props runState 1 (the belt runs at its own 1 km/h); the speed
//   (props CurrentSpeed <km/h>) only once it moves. Stop = pause = props runState 0. Live data as "props" lines,
//   often partial: runState, CurrentSpeed, RunningTotalTime s, RunningSteps, RunningDistance m, BurnCalories
//   (1/1000 kcal), Max (top speed). "props Error ErrorCode -5000 … -9999" = the pad refuses (retry the start).
namespace ks1234 {
constexpr uint16_t kService = 0x1234, kWrite = 0xFED7, kNotify = 0xFED8;
// Firmware versions differ in the alphabet (a few letters swapped): kTables of them. Incoming lines tell which.
constexpr int kTables = 7;
// Names: KS-ST-K12PRO, KS-R1AC, KS-HC-R1AA/AC (R2), KS-X21…, KS-HDSC/HDSY/NACH/NGCH-X21C, KS-NACH-MXG (X23,
// table 6), KS-NGCH-G1C (G1, table 5). table = the alphabet to start with. A wrong alphabet can still give
// plausible text ("runState 1" read as "runState 0"): another one is only tried for lines that do not read as
// plain text, and the bridge tries the next alphabet when the pad does not answer at all.
bool isName(const char* name, int& table);
// Text -> wire bytes (base64 + \r). Returns the length, 0 if it does not fit.
size_t encode(const char* text, uint8_t* out, size_t cap, int table = 0);
// Wire bytes -> text lines: feed notifications, complete lines come out. Binary frames in between are skipped.
class Lines {
 public:
  template <typename F>
  void feed(const uint8_t* d, size_t n, F onLine) {
    for (size_t i = 0; i < n; i++)  // a binary frame (the pad sends some in between): not part of a line
      if (d[i] != '\r' && !isText(d[i])) return;
    for (size_t i = 0; i < n; i++) {
      uint8_t b = d[i];
      if (b == '\r') {
        char line[200];
        if (len_ && decodeAny(line, sizeof(line))) onLine(line);
        len_ = 0;
      } else if (isText(b)) {
        if (len_ < sizeof(buf_)) buf_[len_++] = (char)b;
        else len_ = 0;  // far too long: not ours
      }
    }
  }
  static bool decode(const char* in, size_t n, char* out, size_t cap, int table = 0);
  static bool isText(uint8_t b);
  int table() const { return table_; }
  void setTable(int t) { table_ = t; }

 private:
  bool decodeAny(char* out, size_t cap);  // the current alphabet, else the one that gives a known line
  char buf_[256] = {};
  size_t len_ = 0;
  int table_ = 0;
};
struct State {
  int controlMode = 0;  // 1 the bridge, 2 the pad's own panel
  int error = 0;        // last ErrorCode (0 = none)
  float maxKmh = 0;
};
// Merges one "props" line into the reading. Returns true if it was a props line.
bool parseProps(const char* line, Reading& r, State& st);
}  // namespace ks1234

// True (and Assault, WdWay): status only, notifications on A026E01D in service A026EE07-0A7D-4AB3-97FA-F1500F9FEB8B.
//   16 bytes: [6..7] speed 0.01 km/h (little-endian), [14] incline 0.1 %; 19 bytes: [7..8] speed; 4 bytes: [2]
//   incline 0.1 %. Assault: 16 bytes, speed [5..6]. WdWay: 18 bytes, speed [6..7], incline [16] 0.1 %.
namespace truetm {
enum Kind : uint8_t { TRUE_, ASSAULT, WDWAY };
bool isName(const char* name, Kind& kind);
constexpr const char* kService = "a026ee07-0a7d-4ab3-97fa-f1500f9feb8b";
constexpr const char* kNotify = "a026e01d-0a7d-4ab3-97fa-f1500f9feb8b";
// Updates speed/incline in r; true if it was a known frame.
bool parse(const uint8_t* d, size_t n, Kind kind, Reading& r);
}  // namespace truetm

// LifeSpan walking desks: FFF0, write FFF2, notify FFF1, 5-byte requests, one answer each (A1 AA x y ..):
//   A1 82 speed (x + y/100 km/h), A1 85 distance (x + y/100 km), A1 87 kcal (x y big-endian), A1 89 time
//   (x h, y min, next s), A1 88 steps (x y big-endian). D0 <whole> <hundredths> 00 00 = speed, E1 = start,
//   E0 = stop. Connect: 02, C2, E9 FF, E4 00 F4.
namespace lifespan {
bool isName(const char* name);  // "LIFESPAN…"
enum Query : uint8_t { Q_NONE = 0, Q_SPEED = 0x82, Q_DIST = 0x85, Q_STEPS = 0x88, Q_KCAL = 0x87, Q_TIME = 0x89 };
size_t query(Query q, uint8_t* out5);
size_t speed(uint16_t speed100, uint8_t* out5);
constexpr uint8_t kStart[] = {0xE1, 0, 0, 0, 0};
constexpr uint8_t kStop[] = {0xE0, 0, 0, 0, 0};
size_t connectSequence(Write* out, size_t max);
// The answer to the last query, into r. False if it does not look like one.
bool parse(const uint8_t* d, size_t n, Query last, Reading& r);
}  // namespace lifespan

// Focus (EW-TM-…, E450…): FFF0, write FFF2, notify FFF1. Frames F0 <cmd> <n> <n bytes> <sum of all before>.
//   C3 03 <op> <speed 0.1 km/h> <incline>: op 00 = keep-alive, 01 start, 02 stop, 03 speed + incline.
//   Status: 20 bytes, [10] speed 0.1 km/h, [11] incline.
namespace focus {
bool isName(const char* name);
size_t frame(uint8_t cmd, const uint8_t* data, size_t n, uint8_t* out, size_t cap);
size_t control(uint8_t op, uint16_t speed100, int incline, uint8_t* out7);
size_t connectSequence(Write* out, size_t max);
bool parse(const uint8_t* d, size_t n, Reading& r);
}  // namespace focus

// Pafers (PAFERS_…; the same name is used by its bikes and rowers): service 72D70001-501F-46F7-95F9-23846EE1ABA3,
//   write …0002, notify …0003. Frames 55 <cmd> <n> <data>: 0A 01 01 start, 0A 01 02 stop, 0F 02 <km/h> <1/100>
//   speed, 11 01 <incline> incline, 0D 0A FF.. keep-alive. Status: 13 bytes, [9] + [10]/100 km/h, [11] incline;
//   55 09 01 01 / 00 = started / stopped on the console.
namespace pafers {
bool isName(const char* name);
constexpr const char* kService = "72d70001-501f-46f7-95f9-23846ee1aba3";
constexpr const char* kWrite = "72d70002-501f-46f7-95f9-23846ee1aba3";
constexpr const char* kNotify = "72d70003-501f-46f7-95f9-23846ee1aba3";
size_t speed(uint16_t speed100, uint8_t* out5);
size_t incline(int incline, uint8_t* out4);
constexpr uint8_t kStart[] = {0x55, 0x0A, 0x01, 0x01};
constexpr uint8_t kStop[] = {0x55, 0x0A, 0x01, 0x02};
constexpr uint8_t kKeepAlive[] = {0x55, 0x0D, 0x0A, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
size_t connectSequence(Write* out, size_t max);
bool parse(const uint8_t* d, size_t n, Reading& r);
}  // namespace pafers

// Wahoo KICKR RUN: FTMS for the data and the incline; the speed goes to A026E03E (write + notify):
//   19 00 once (remote control on), then 02 <speed in um/s, 3 bytes little-endian> 00 <FF first time, 0A after>.
//   The treadmill asks for a push on its paddle before it follows: FE 86 01 <id 4 bytes> is answered with
//   87 <id>, FD E0 01 <a> <b> (paddle pushed) with E0 <a> <b>; FD E0 02 = waiting for the paddle.
namespace kickrun {
bool isName(const char* name);  // "KICKR RUN…"
constexpr const char* kCommand = "a026e03e-0a7d-4ab3-97fa-f1500f9feb8b";
constexpr uint8_t kRemote[] = {0x19, 0x00};
size_t speed(uint16_t speed100, bool first, uint8_t* out6);
// A notification: reply = what to answer (may be empty). Returns 1 paddle pushed, 2 waiting for the paddle,
// 3 device id, 0 other.
int handle(const uint8_t* d, size_t n, uint8_t* reply, size_t& replyLen);
}  // namespace kickrun

// Technogym MyRun: FTMS, but its control point wants "request control" with a code (00 93 F0 51 E8 1B 42 92 8E),
//   and a few settings first, as text one byte per write (without response) on DF1EB8E4-…:
//   @DISABLE_PACE#, @SSIUNITS#, @RJSK_EN 1#, @LJSK_EN 1#.
// Merach MRK-T…: an FTMS treadmill whose control point only listens after AA 01 00 01 55 on 59554C55-… (indicate).
namespace merachunlock {
constexpr const char* kChr = "59554c55-0000-6666-8888-4d4552414348";
constexpr uint8_t kUnlock[] = {0xAA, 0x01, 0x00, 0x01, 0x55};
}  // namespace merachunlock

namespace technogym {
constexpr const char* kCustom = "df1eb8e4-1753-4bb9-a6a6-e018040af0a3";
constexpr uint8_t kRequestControl[] = {0x00, 0x93, 0xF0, 0x51, 0xE8, 0x1B, 0x42, 0x92, 0x8E};
constexpr const char* const kSettings[] = {"@DISABLE_PACE#", "@SSIUNITS#", "@RJSK_EN 1#", "@LJSK_EN 1#"};
}  // namespace technogym

// Octane Zero Runner ZR7 / ZR8 (no belt: status only): service 96DC867D-7A83-4C22-B6BE-6381D727AEDA, notify …867E,
//   write …867F. Frames A5 <n> <n bytes> where the last but one is 01 and all bytes after the length add up to 0
//   (mod 256); may come in pieces. Fields: <tag> <value>: 06 (8 bytes, time), 03 (1, state), 3A (2, cadence),
//   23 (2, pace s/km, little-endian), 24 (2, average pace), 0B (2, distance), 0D (2, kcal), DF (2), 0E (6), 39/20 (4).
//   Connect: A5 04 21 05 01 D9 and A5 04 21 70 01 6E.
namespace octane {
bool isName(const char* name);  // "ZR7…", "ZR8…"
constexpr const char* kService = "96dc867d-7a83-4c22-b6be-6381d727aeda";
constexpr const char* kNotify = "96dc867e-7a83-4c22-b6be-6381d727aeda";
constexpr const char* kWrite = "96dc867f-7a83-4c22-b6be-6381d727aeda";
constexpr uint8_t kInit1[] = {0xA5, 0x04, 0x21, 0x05, 0x01, 0xD9};
constexpr uint8_t kInit2[] = {0xA5, 0x04, 0x21, 0x70, 0x01, 0x6E};
// Feed notifications; true when a whole frame updated r (speed from the pace; cadence 0 = stopped).
class Assembler {
 public:
  bool feed(const uint8_t* d, size_t n, Reading& r);
 private:
  uint8_t buf_[64] = {};
  size_t len_ = 0;
};
bool parseFrame(const uint8_t* f, size_t n, Reading& r);
}  // namespace octane

// iFit Wi-Fi consoles (older ProForm / NordicTrack): a WebSocket at ws://<console>/control with JSON text messages
//   {"values":{"KPH":"8.0","Incline":"2.5","Kilometers":"1.23","Chest Pulse":"120",...}}, values as strings (or
//   numbers); "Current KPH" / "Actual Incline" where the console has both. Speed and incline are set with
//   {"type":"set","values":{"KPH":"8.0"}} / {"Incline":"2.5"} (incline in 0.5 steps). No start/stop command.
namespace ifit {
struct Values {
  bool hasSpeed = false, hasIncline = false, hasKm = false, hasHr = false, hasMaxKph = false, hasMaxIncline = false;
  float kph = 0, incline = 0, km = 0, maxKph = 0, maxIncline = 0;
  uint8_t hr = 0;
};
bool parse(const char* json, size_t n, Values& out);  // false: no known value in it
size_t setSpeed(float kph, char* out, size_t cap);     // the JSON text to send
size_t setIncline(float pct, char* out, size_t cap);   // rounded to 0.5
}  // namespace ifit

// Foot sensors (Stryd, Zwift RunPod, Polar Stride, …): the standard Running Speed and Cadence service (0x1814),
//   measurement 2A53: flags (bit 0 stride length, bit 1 total distance, bit 2 running), speed (1/256 m/s),
//   cadence (/min), [stride (cm)], [total distance (1/10 m), 4 bytes]. Stryd adds Cycling Power (0x1818): 2A63
//   flags (2 bytes), power (W, signed 16-bit).
namespace rsc {
struct Data {
  uint16_t speed100 = 0;  // km/h x 100
  uint8_t cadence = 0;
  bool hasStride = false, hasDistance = false, running = false;
  uint16_t strideCm = 0;
  uint32_t distDm = 0;    // total distance, 1/10 m
};
bool parse(const uint8_t* d, size_t n, Data& out);
bool parsePower(const uint8_t* d, size_t n, int16_t& watts);
}  // namespace rsc

// Brands with their own protocol that the bridge recognises but does not read (yet). nullptr if none.
const char* unsupportedBrand(const char* name);

}  // namespace brands
