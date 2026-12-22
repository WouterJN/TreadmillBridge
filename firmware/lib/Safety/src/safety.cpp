#include "safety.h"

#include <math.h>
#include <string.h>
#include <strings.h>

namespace safety {

const char* stopReason(const RunState& s) {
  if (s.autoStop && s.msSinceHeartbeat > s.heartbeatS * 1000UL) return "heartbeat lost";
  if (s.maxRunMin > 0 && !s.starting && s.msRunning > s.maxRunMin * 60000UL) return "max run time";
  if (s.fresh && s.speedKmh > s.maxSpeedKmh + s.overspeedMarginKmh) return "overspeed reported by treadmill";
  if (s.starting && s.msInPhase > s.startTimeoutMs) return "did not reach RUNNING within 20 s";
  return nullptr;
}

uint8_t ConsoleWatch::tick(uint32_t now, float speed, int incline, float sentSpeed, int sentIncline, uint32_t lastSend,
                           bool holdingSpeed, bool holdingIncline) {
  if (fabsf(speed - seenSpd_) > 0.05f) {  // compared with where it stood still: a slow ramp in tiny steps also counts
    spdSince_ = now;
    seenSpd_ = speed;
  }
  if (incline != seenInc_) incSince_ = now;
  seenInc_ = incline;
  if (fabsf(speed - sentSpeed) < 0.15f) spdReached_ = true;
  if (incline == sentIncline) incReached_ = true;
  uint8_t r = NONE;
  bool quiet = now - lastSend > 4000;
  if (!holdingSpeed && spdReached_ && speed > 0 && quiet && now - spdSince_ > 3000 && fabsf(speed - sentSpeed) >= 0.25f) {
    r |= SPEED;
    spdReached_ = false;
  }
  if (!holdingIncline && incReached_ && quiet && now - incSince_ > 4000 && incline != sentIncline) {
    r |= INCLINE;
    incReached_ = false;
  }
  return r;
}

void OwnValues::sent(uint32_t now, float speed, int incline, float prevSpeed, int prevIncline) {
  if (ownSpd_ || fabsf(speed - prevSpeed) > 0.04f) {
    ownSpd_ = spdReached_ = away_ = false;
    setSpd_ = -1;
    spdSent_ = now;
  }
  if (ownInc_ || incline != prevIncline) {
    ownInc_ = incReached_ = false;
    setInc_ = -1;
    incSent_ = now;
  }
}

void OwnValues::tick(uint32_t now, float speed, int incline, float targetSpeed, int targetIncline) {
  if (speed >= 1.0f) {  // slower = starting or stopping: says nothing about the speed you want
    if (fabsf(speed - stillSpd_) > 0.05f) {
      stillSpd_ = speed;
      spdSince_ = now;
    }
    liveSpd_ = speed;
    const float off = fabsf(speed - targetSpeed);
    const bool quiet = now - spdSent_ > 4000, still = now - spdSince_ > 3000;
    if (off < 0.25f) away_ = false;
    if (off < 0.15f) {
      spdReached_ = true;
      ownSpd_ = false;
    } else if (off >= 0.25f) {
      if (!away_) awaySince_ = now;
      away_ = true;
      if (quiet && (still || (spdReached_ && now - awaySince_ > 700))) ownSpd_ = true;
    }
    if (quiet && still) setSpd_ = off < 0.25f ? targetSpeed : speed;
  }
  if (incline != liveInc_) incSince_ = now;
  liveInc_ = incline;
  if (incline == targetIncline) {
    incReached_ = true;
    ownInc_ = false;
  } else if (incReached_ && now - incSent_ > 4000) {
    ownInc_ = true;
  }
  if (incReached_ && now - incSince_ > 4000) setInc_ = incline;
}

int zwiftIncline(int16_t grade100, int strengthPct, int maxIncline) {
  float inc = grade100 / 100.0f * strengthPct / 100.0f;
  if (inc < 0) inc = 0;
  int v = (int)lroundf(inc);
  if (maxIncline < 0) maxIncline = 0;
  return v > maxIncline ? maxIncline : v;
}

bool sameSite(const char* from, const char* host) {
  if (!from || !*from) return true;
  const char* p = strstr(from, "://");
  if (!p) return false;  // "null" or something odd
  p += 3;
  size_t n = strcspn(p, "/");
  if (!host || n == 0 || strlen(host) != n) return false;
  return strncasecmp(p, host, n) == 0;
}

}  // namespace safety
