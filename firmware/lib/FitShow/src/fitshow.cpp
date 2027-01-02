#include "fitshow.h"

namespace fitshow {

uint8_t checksum(const uint8_t* payload, size_t len) {
  uint8_t x = 0;
  for (size_t i = 0; i < len; i++) x ^= payload[i];
  return x;
}

size_t buildFrame(const uint8_t* payload, size_t len, uint8_t* out, size_t cap) {
  if (len == 0 || len > kMaxPayload || cap < len + 3) return 0;
  out[0] = kStx;
  for (size_t i = 0; i < len; i++) out[1 + i] = payload[i];
  out[1 + len] = checksum(payload, len);
  out[2 + len] = kEtx;
  return len + 3;
}

bool isValidFrame(const uint8_t* f, size_t len) {
  if (len < 4 || len > kMaxFrame) return false;
  if (f[0] != kStx || f[len - 1] != kEtx) return false;
  return checksum(f + 1, len - 3) == f[len - 2];
}

bool isReadOnlyCommand(uint8_t cmd) {
  return cmd == CMD_INFO || cmd == CMD_STATUS || cmd == CMD_DATA;
}

static uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

bool parseStatus(const uint8_t* f, size_t len, Status& out) {
  if (!isValidFrame(f, len) || f[1] != CMD_STATUS) return false;
  out = Status{};
  if (len >= 5) out.state = f[2];  // shortest status reply: 02 51 <state> <cs> 03
  if (len >= 6 && len < 16) {      // fault / safety replies may carry a code (seen in the FitShow app, not on our TR200i)
    out.hasCode = true;
    out.code = f[3];
  }
  if (len >= 16) {
    out.hasMetrics = true;
    out.speedRaw = f[3];
    out.incline = (int8_t)f[4];
    out.seconds = le16(f + 5);
    out.distanceRaw = le16(f + 7);
    out.kcal = le16(f + 9);
    out.steps = le16(f + 11);
    out.heartRate = f[13];
  }
  return true;
}

bool setStatusHeartRate(uint8_t* f, size_t len, uint8_t bpm) {
  if (!isValidFrame(f, len) || f[1] != CMD_STATUS || len < 16) return false;
  f[13] = bpm;
  f[len - 2] = checksum(f + 1, len - 3);
  return true;
}

bool setStatusIncline(uint8_t* f, size_t len, int8_t incline) {
  if (!isValidFrame(f, len) || f[1] != CMD_STATUS || len < 16) return false;
  f[4] = (uint8_t)incline;
  f[len - 2] = checksum(f + 1, len - 3);
  return true;
}

bool setTargetIncline(uint8_t* f, size_t len, int8_t incline) {
  if (!isValidFrame(f, len) || f[1] != CMD_CONTROL || len < 7 || f[2] != 0x02) return false;
  f[4] = (uint8_t)incline;
  f[len - 2] = checksum(f + 1, len - 3);
  return true;
}

const char* stateName(uint8_t state) {
  switch (state) {
    case 0: return "normal";
    case 1: return "end";
    case 2: return "start";
    case 3: return "running";
    case 4: return "stop";
    case 5: return "fault";
    case 6: return "safety key / sleep";
    case 7: return "study";
    case 10: return "paused";
    default: return "unknown";
  }
}

// A status of a moving or paused belt carries values: a short one may be the first part of a longer frame.
bool FrameAssembler::cutStatus() const {
  return buf_[1] == CMD_STATUS && len_ < 16 && (buf_[2] == 3 || buf_[2] == 4 || buf_[2] == STATE_PAUSED);
}

void FrameAssembler::feed(const uint8_t* data, size_t len, Handler handler, void* ctx) {
  // Nearly always a notification is exactly one frame. Taken as a whole: a counter that happens to be 0x03 behind a
  // byte that happens to match the checksum would otherwise end the frame too early (once in every longer workout).
  if (isValidFrame(data, len)) {
    len_ = 0;
    if (handler) handler(data, len, ctx);
    return;
  }
  for (size_t i = 0; i < len; i++) {
    uint8_t b = data[i];
    if (len_ == 0 && b != kStx) continue;  // wait for start of frame
    buf_[len_++] = b;
    // 0x03 can also occur inside data, so only accept it as the end
    // when the checksum works out.
    // does another frame (02 5x) or nothing follow?
    const bool atEnd = i + 1 == len || (i + 2 < len && data[i + 1] == kStx && (data[i + 2] & 0xF8) == 0x50);
    if (b == kEtx && isValidFrame(buf_, len_) && (atEnd || !cutStatus())) {
      if (handler) handler(buf_, len_, ctx);
      len_ = 0;
    } else if (len_ >= kMaxFrame) {
      len_ = 0;  // garbage, resync on next STX
    }
  }
}

size_t toHex(const uint8_t* data, size_t len, char* out, size_t cap) {
  static const char* digits = "0123456789ABCDEF";
  size_t n = 0;
  if (cap == 0) return 0;
  for (size_t i = 0; i < len; i++) {
    size_t need = (i ? 3 : 2);
    if (n + need + 1 > cap) break;
    if (i) out[n++] = ' ';
    out[n++] = digits[data[i] >> 4];
    out[n++] = digits[data[i] & 0x0F];
  }
  out[n] = '\0';
  return n;
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

size_t parseHex(const char* s, uint8_t* out, size_t cap) {
  size_t n = 0;
  int hi = -1;
  for (; *s; s++) {
    char c = *s;
    if (c == ' ' || c == ':' || c == '-' || c == ',') {
      if (hi >= 0) return 0;  // separator in the middle of a byte
      continue;
    }
    int v = hexVal(c);
    if (v < 0) return 0;
    if (hi < 0) {
      hi = v;
    } else {
      if (n >= cap) return 0;
      out[n++] = (uint8_t)((hi << 4) | v);
      hi = -1;
    }
  }
  return hi >= 0 ? 0 : n;
}

}  // namespace fitshow
