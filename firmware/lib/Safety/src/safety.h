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

// ---- a value changed on the treadmill after the bridge set it (control.cpp) ----
// Speed and incline often go to the treadmill together. When only one of them is changed (page, Home Assistant, Zwift
// hills), the other one must stay what the belt is set to: the bridge's target, or your own value from the treadmill.
// Until the belt reaches the target, the target counts: it is still on its way there. From 4 s after a send:
//  - reached first and then somewhere else (speed for 0.7 s): changed on the treadmill, so its live value counts.
//  - speed: also when it never got to the target but stands still (3 s) elsewhere.
//  - incline: only after it was reached, as some treadmills never report their incline (always 0).
// The settled values are the last ones that stood still: a treadmill that pauses itself slows down first, and a resume
// must go back to the speed from before that.
class OwnValues {
 public:
  void reset(uint32_t now) { *this = OwnValues(); spdSent_ = incSent_ = now; }
  // The bridge sent these targets; prev* = the targets before.
  void sent(uint32_t now, float speed, int incline, float prevSpeed, int prevIncline);
  void tick(uint32_t now, float speed, int incline, float targetSpeed, int targetIncline);
  float speed(float target) const { return ownSpd_ ? liveSpd_ : target; }
  int incline(int target) const { return ownInc_ ? liveInc_ : target; }
  float settledSpeed(float target) const { return setSpd_ > 0 ? setSpd_ : target; }
  int settledIncline(int target) const { return setInc_ >= 0 ? setInc_ : target; }

 private:
  float liveSpd_ = 0, stillSpd_ = -1, setSpd_ = -1;  // stillSpd_: where the speed stands still, since spdSince_
  int liveInc_ = -1000, setInc_ = -1;
  uint32_t spdSince_ = 0, incSince_ = 0, spdSent_ = 0, incSent_ = 0, awaySince_ = 0;
  bool ownSpd_ = false, ownInc_ = false, spdReached_ = false, incReached_ = false, away_ = false;
};

// ---- Zwift hills (relay.cpp) ----
// Route gradient (0.01 %) x hill strength (%) -> whole incline %, never below 0 (downhill is flat), never above max.
int zwiftIncline(int16_t grade100, int strengthPct, int maxIncline);

// ---- requests from another website (web.cpp) ----
// from = the request's Origin (or Referer) header, host = its Host header. True when the request may be served:
// no header (scripts, Home Assistant) or the same host. "null" origins (sandboxed / file pages) are refused.
bool sameSite(const char* from, const char* host);

}  // namespace safety
