#include "fitshow_sw.h"

#include <string.h>

namespace fitshow {

bool isSwName(const char* n, bool strict) {
  if (!n || strlen(n) != 14 || (n[0] | 0x20) != 's' || (n[1] | 0x20) != 'w') return false;
  if (!strict) return true;
  for (int i : {2, 3, 4, 5, 10, 11, 12, 13})
    if (n[i] < '0' || n[i] > '9') return false;
  return n[9] == '-';
}

size_t SwModule::next(uint32_t now, uint8_t state, uint8_t* p) {
  const bool moving = state == 2 || state == 3 || state == 4 || state == STATE_PAUSED;
  if (txAt_ && now - txAt_ < 300) return 0;
  auto send = [&](std::initializer_list<uint8_t> b) {
    txAt_ = now ? now : 1;
    size_t n = 0;
    for (uint8_t x : b) p[n++] = x;
    return n;
  };
  if (moving) {
    if (confirmed_ == 0) return confirmed_ = 1, send({CMD_DATA, 0x02, 0x00});
    if (confirmed_ == 1) {
      confirmed_ = 2;
      memcpy(p, kSwUser, sizeof(kSwUser));
      txAt_ = now ? now : 1;
      return sizeof(kSwUser);
    }
    return now - txAt_ >= 500 ? send({CMD_STATUS}) : 0;
  }
  if (confirmed_) confirmed_ = sent_ = 0;  // the workout is over: register for the next one
  if (!registered()) {
    if (pollNext_) return pollNext_ = false, send({CMD_STATUS});  // how is the belt? it may start meanwhile
    pollNext_ = true;
    return sent_++ < kHellos ? send({CMD_INFO, 0x05}) : send({CMD_DATA, 0x01, kSwUser[2], kSwUser[3], 0x00, 0x00});
  }
  return now - txAt_ >= 1000 ? send({CMD_STATUS}) : 0;
}

void SwModule::apply(const uint8_t* f, size_t len, uint32_t now, Status& s) {
  if (!s.hasMetrics || len < 16) {
    counting_ = false;
    if (s.state != STATE_PAUSED) meters_ = 0, seconds_ = 0;
    return;
  }
  auto be16 = [f](size_t i) { return (uint16_t)(f[i] << 8 | f[i + 1]); };
  s.seconds = (uint16_t)(f[5] * 60 + f[6]);
  s.kcal = be16(9);
  s.steps = be16(11);
  if (s.seconds < seconds_) counting_ = false, meters_ = 0;  // its counters began again
  if (counting_) {
    uint32_t dt = now - statusAt_;
    if (dt > 5000) dt = (s.seconds - seconds_) * 1000u;  // connection lost for a moment: by its own clock
    meters_ += s.speedKmh() / 3.6f * dt / 1000.0f;
  }
  seconds_ = s.seconds;
  counting_ = true;
  statusAt_ = now;
  s.distanceRaw = meters_ < 65535 ? (uint16_t)meters_ : 65535;
}

}  // namespace fitshow
