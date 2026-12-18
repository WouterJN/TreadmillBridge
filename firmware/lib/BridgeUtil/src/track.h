#pragma once
// Compact form of the samples of a workout for the flash: only what changed since the sample before. A steady run
// takes 2-3 bytes per sample instead of 10.
//   byte 0: bit 0 = the time step follows (else the normal step), bit 1 = speed follows, bit 2 = incline follows,
//           bits 4-7 = heart rate change (-7..7; -8 = the heart rate itself follows)
//   then: [time step] [distance step] [speed change, zigzag] [incline] [heart rate]; numbers as varints
#include <stddef.h>
#include <stdint.h>

namespace bridge {

struct __attribute__((packed)) TrackSample {
  uint16_t t;         // s since the start
  uint32_t distM;
  uint16_t speed100;  // 0.01 km/h
  uint8_t hr;         // 0 = none
  int8_t incline;
};

class TrackCodec {
 public:
  static constexpr size_t kMaxBytes = 16;  // of one sample
  explicit TrackCodec(uint16_t every) : every_(every) {}

  size_t encode(const TrackSample& s, uint8_t* out) {
    uint8_t f = 0;
    size_t n = 1;
    uint16_t dt = s.t - p_.t;
    if (dt != every_) f |= 1, n += varint(dt, out + n);
    n += varint(s.distM - p_.distM, out + n);
    int32_t dv = (int32_t)s.speed100 - p_.speed100;
    if (dv) f |= 2, n += varint(((uint32_t)dv << 1) ^ (uint32_t)(dv >> 31), out + n);
    if (s.incline != p_.incline) f |= 4, out[n++] = (uint8_t)s.incline;
    int dh = (int)s.hr - p_.hr;
    if (dh < -7 || dh > 7) dh = -8, out[n++] = s.hr;
    out[0] = f | (uint8_t)((dh & 0xF) << 4);
    p_ = s;
    return n;
  }

  // get() gives the next byte, or a negative number at the end. False at the end or when the data stops halfway.
  template <class Get>
  bool decode(TrackSample& s, Get get) {
    int f = get();
    if (f < 0) return false;
    uint32_t v;
    TrackSample q = p_;
    if (f & 1) {
      if (!unvarint(v, get)) return false;
      q.t += (uint16_t)v;
    } else {
      q.t += every_;
    }
    if (!unvarint(v, get)) return false;
    q.distM += v;
    if (f & 2) {
      if (!unvarint(v, get)) return false;
      q.speed100 += (uint16_t)((v >> 1) ^ (0u - (v & 1)));
    }
    int b;
    if (f & 4) {
      if ((b = get()) < 0) return false;
      q.incline = (int8_t)b;
    }
    int dh = (f >> 4) & 0xF;
    if (dh == 8) {
      if ((b = get()) < 0) return false;
      q.hr = (uint8_t)b;
    } else {
      q.hr += (uint8_t)(dh > 8 ? dh - 16 : dh);
    }
    s = p_ = q;
    return true;
  }

 private:
  static size_t varint(uint32_t v, uint8_t* o) {
    size_t n = 0;
    while (v > 0x7F) o[n++] = (uint8_t)(v | 0x80), v >>= 7;
    o[n++] = (uint8_t)v;
    return n;
  }
  template <class Get>
  static bool unvarint(uint32_t& v, Get get) {
    v = 0;
    for (int shift = 0; shift < 35; shift += 7) {
      int b = get();
      if (b < 0) return false;
      v |= (uint32_t)(b & 0x7F) << shift;
      if (!(b & 0x80)) return true;
    }
    return false;
  }
  uint16_t every_;
  TrackSample p_{};
};

}  // namespace bridge
