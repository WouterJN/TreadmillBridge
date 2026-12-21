#pragma once
// Safety decisions, kept free of Arduino so they are unit-tested on the computer (test/test_safety).
// The firmware (control.cpp, program.cpp, relay.cpp, web.cpp) only feeds them its state.
#include <stdint.h>

namespace safety {

// ---- auto-stop while the bridge runs the belt (control.cpp) ----
struct RunState {
  bool starting = false;       // phase Starting (else Running)
  uint32_t msInPhase = 0;      // since Starting / Running began
  uint32_t msRunning = 0;      // since the belt runs (max run time)
  uint32_t msSinceHeartbeat = 0;
  bool autoStop = true;        // setting auto_stop
  uint32_t heartbeatS = 20;    // setting heartbeat_s
  uint32_t maxRunMin = 0;      // 0 = no limit
  bool fresh = false;          // the treadmill's report is recent
  float speedKmh = 0;          // what the treadmill reports
  float maxSpeedKmh = 18;      // the bridge's limit
  float overspeedMarginKmh = 1;
  uint32_t startTimeoutMs = 20000;
};
// nullptr = keep running; else why the belt must stop now.
const char* stopReason(const RunState& s);

// ---- "Your changes hold": a change at the console (program.cpp) ----
// The belt settles at another speed or incline than the program sent: that is a change of yours. Only after the
// belt first reached the value sent (a slow motor, or a treadmill that cannot go there, is not a change), only 4 s
// after the last send, and only once the value has stood still (speed 3 s, incline 4 s).
class ConsoleWatch {
 public:
  enum : uint8_t { NONE = 0, SPEED = 1, INCLINE = 2 };
  void reset() { *this = ConsoleWatch(); }
  void sentSpeed() { spdReached_ = false; }    // the program sent a new speed
  void sentIncline() { incReached_ = false; }  // ... a new incline
  // Returns SPEED and/or INCLINE when that value is now yours (hold it); holding* = already held.
  uint8_t tick(uint32_t now, float speed, int incline, float sentSpeed, int sentIncline, uint32_t lastSend,
               bool holdingSpeed, bool holdingIncline);

 private:
  float seenSpd_ = -1;
  int seenInc_ = -1000;
  uint32_t spdSince_ = 0, incSince_ = 0;
  bool spdReached_ = false, incReached_ = false;
};

// ---- a value changed on the treadmill while the bridge runs the belt (control.cpp) ----
// Speed and incline always go to the treadmill together. When only one of them is changed (page, Home Assistant), the
// other one must stay what the belt really does: the bridge's target, or your own value from the treadmill's buttons.
//  - speed: yours when it stands still (3 s) away from the target, from 4 s after the last send.
//  - incline: also only after the belt first reached the target: an incline motor can start late, and some treadmills
//    never report their incline (always 0).
class OwnValues {
 public:
  void reset(uint32_t now) { *this = OwnValues(); spdSent_ = incSent_ = now; }
  // The bridge sent these targets; prev* = the targets before.
  void sent(uint32_t now, float speed, int incline, float prevSpeed, int prevIncline);
  void tick(uint32_t now, float speed, int incline, float targetSpeed, int targetIncline);
  float speed(float target) const { return ownSpd_ ? seenSpd_ : target; }
  int incline(int target) const { return ownInc_ ? seenInc_ : target; }

 private:
  float seenSpd_ = -1;
  int seenInc_ = -1000;
  uint32_t spdSince_ = 0, incSince_ = 0, spdSent_ = 0, incSent_ = 0;
  bool ownSpd_ = false, ownInc_ = false, incReached_ = false;
};

// ---- Zwift hills (relay.cpp) ----
// Route gradient (0.01 %) x hill strength (%) -> whole incline %, never below 0 (downhill is flat), never above max.
int zwiftIncline(int16_t grade100, int strengthPct, int maxIncline);

// ---- requests from another website (web.cpp) ----
// from = the request's Origin (or Referer) header, host = its Host header. True when the request may be served:
// no header (scripts, Home Assistant) or the same host. "null" origins (sandboxed / file pages) are refused.
bool sameSite(const char* from, const char* host);

}  // namespace safety
