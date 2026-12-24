#pragma once
// When does the bridge look for a new firmware version by itself? Checking restarts it for about 30 s without Bluetooth,
// so never while somebody uses it or is about to.
#include <stdint.h>

namespace bridge {

struct UpdateClock {
  uint32_t now = 0;      // epoch, local clock set
  int weekday = 0;       // 0 = Sunday
  int hour = 0, minute = 0;  // local time
  uint32_t checked = 0;  // last check that worked (epoch, 0 = never)
  uint32_t tried = 0;    // last automatic try, also a failed one
  uint32_t quietS = 0;   // so long nobody walks and no app is connected
  bool treadmillOn = false;  // connected to the treadmill: somebody may start any moment
};

// Weekly, Sunday night between 03:30 and 04:00. A bridge that is off then (switched with the treadmill) makes up for it
// after 8 days, once it has been left alone for a while.
inline bool updateCheckDue(const UpdateClock& c) {
  constexpr uint32_t kDay = 86400;
  if (c.tried && c.now - c.tried < kDay * 5 / 6) return false;  // also after a try that failed: not again today
  if (c.weekday == 0 && c.hour == 3 && c.minute >= 30 && c.now - c.checked > 6 * kDay) return true;
  if (c.now - c.checked <= 8 * kDay) return false;
  return c.quietS >= (c.checked == 0 ? 1800u : c.treadmillOn ? 900u : 180u);  // a new bridge is still being set up
}

}  // namespace bridge
