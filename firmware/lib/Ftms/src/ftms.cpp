#include "ftms.h"

#include <math.h>
#include <stdio.h>

namespace ftms {

namespace {

// Little-endian reader that refuses to read past the end.
struct Reader {
  const uint8_t* d;
  size_t len;
  size_t pos = 0;
  bool ok = true;

  // Explicit constructor: the ESP32 toolchain builds as C++11, where a struct with
  // default member initializers can't be brace-initialized as an aggregate.
  Reader(const uint8_t* data, size_t length) : d(data), len(length) {}

  bool need(size_t n) {
    if (pos + n > len) ok = false;
    return ok;
  }
  uint8_t u8() {
    if (!need(1)) return 0;
    return d[pos++];
  }
  uint16_t u16() {
    if (!need(2)) return 0;
    uint16_t v = (uint16_t)(d[pos] | (d[pos + 1] << 8));
    pos += 2;
    return v;
  }
  int16_t s16() { return (int16_t)u16(); }
  uint32_t u24() {
    if (!need(3)) return 0;
    uint32_t v = (uint32_t)d[pos] | ((uint32_t)d[pos + 1] << 8) | ((uint32_t)d[pos + 2] << 16);
    pos += 3;
    return v;
  }
  uint32_t u32() {
    if (!need(4)) return 0;
    uint32_t v = (uint32_t)d[pos] | ((uint32_t)d[pos + 1] << 8) | ((uint32_t)d[pos + 2] << 16) |
                 ((uint32_t)d[pos + 3] << 24);
    pos += 4;
    return v;
  }
};

}  // namespace

bool parseTreadmillData(const uint8_t* d, size_t len, TreadmillData& out) {
  out = TreadmillData{};
  Reader r{d, len};
  uint16_t f = r.u16();
  out.flags = f;
  // Bit 0 is "More Data": when it is 0 the instantaneous speed IS present.
  if (!(f & (1 << 0))) { out.hasSpeed = true; out.speedKmh = r.u16() / 100.0f; }
  if (f & (1 << 1)) { out.hasAvgSpeed = true; out.avgSpeedKmh = r.u16() / 100.0f; }
  if (f & (1 << 2)) { out.hasDistance = true; out.distanceM = r.u24(); }
  if (f & (1 << 3)) { out.hasIncline = true; out.inclinePct = r.s16() / 10.0f; out.rampDeg = r.s16() / 10.0f; }
  if (f & (1 << 4)) { out.hasElevation = true; out.elevGainPosM = r.u16(); out.elevGainNegM = r.u16(); }
  if (f & (1 << 5)) { out.hasPace = true; out.paceKmMin = r.u8() / 10.0f; }
  if (f & (1 << 6)) { out.hasAvgPace = true; out.avgPaceKmMin = r.u8() / 10.0f; }
  if (f & (1 << 7)) {
    out.hasEnergy = true;
    out.kcalTotal = r.u16();
    out.kcalPerHour = r.u16();
    out.kcalPerMin = r.u8();
    if (out.kcalTotal == 0xFFFF) out.hasEnergy = false;  // "not available"
  }
  if (f & (1 << 8)) { out.hasHeartRate = true; out.heartRate = r.u8(); }
  if (f & (1 << 9)) { out.hasMet = true; out.met = r.u8() / 10.0f; }
  if (f & (1 << 10)) { out.hasElapsed = true; out.elapsedS = r.u16(); }
  if (f & (1 << 11)) { out.hasRemaining = true; out.remainingS = r.u16(); }
  if (f & (1 << 12)) { out.hasForcePower = true; out.forceN = r.s16(); out.powerW = r.s16(); }
  return r.ok;
}

void Merger::take(TreadmillData& to, const TreadmillData& p) {
  if (!to.hasSpeed && p.hasSpeed) to.hasSpeed = true, to.speedKmh = p.speedKmh;
  if (!to.hasAvgSpeed && p.hasAvgSpeed) to.hasAvgSpeed = true, to.avgSpeedKmh = p.avgSpeedKmh;
  if (!to.hasDistance && p.hasDistance) to.hasDistance = true, to.distanceM = p.distanceM;
  if (!to.hasIncline && p.hasIncline) to.hasIncline = true, to.inclinePct = p.inclinePct, to.rampDeg = p.rampDeg;
  if (!to.hasElevation && p.hasElevation)
    to.hasElevation = true, to.elevGainPosM = p.elevGainPosM, to.elevGainNegM = p.elevGainNegM;
  if (!to.hasPace && p.hasPace) to.hasPace = true, to.paceKmMin = p.paceKmMin;
  if (!to.hasAvgPace && p.hasAvgPace) to.hasAvgPace = true, to.avgPaceKmMin = p.avgPaceKmMin;
  if (!to.hasEnergy && p.hasEnergy)
    to.hasEnergy = true, to.kcalTotal = p.kcalTotal, to.kcalPerHour = p.kcalPerHour, to.kcalPerMin = p.kcalPerMin;
  if (!to.hasHeartRate && p.hasHeartRate) to.hasHeartRate = true, to.heartRate = p.heartRate;
  if (!to.hasMet && p.hasMet) to.hasMet = true, to.met = p.met;
  if (!to.hasElapsed && p.hasElapsed) to.hasElapsed = true, to.elapsedS = p.elapsedS;
  if (!to.hasRemaining && p.hasRemaining) to.hasRemaining = true, to.remainingS = p.remainingS;
  if (!to.hasForcePower && p.hasForcePower) to.hasForcePower = true, to.forceN = p.forceN, to.powerW = p.powerW;
}

TreadmillData Merger::feed(const TreadmillData& t, uint32_t nowMs) {
  Part& mine = t.hasSpeed ? main_ : rest_;
  const Part& other = t.hasSpeed ? rest_ : main_;
  mine.data = t;
  mine.at = nowMs;
  mine.have = true;
  TreadmillData r = t;
  if (other.have && nowMs - other.at < 5000) take(r, other.data);
  return r;
}

size_t withHeartRate(const uint8_t* in, size_t len, uint8_t bpm, uint8_t* out, size_t maxLen) {
  TreadmillData t;
  if (len < 2 || !parseTreadmillData(in, len, t)) return 0;
  uint16_t f = t.flags;
  // offset of the heart-rate byte = size of the fields before it
  size_t off = 2;
  if (!(f & (1 << 0))) off += 2;
  if (f & (1 << 1)) off += 2;
  if (f & (1 << 2)) off += 3;
  if (f & (1 << 3)) off += 4;
  if (f & (1 << 4)) off += 4;
  if (f & (1 << 5)) off += 1;
  if (f & (1 << 6)) off += 1;
  if (f & (1 << 7)) off += 5;
  bool has = f & (1 << 8);
  size_t n = has ? len : len + 1;
  if (n > maxLen || off > len) return 0;
  for (size_t i = 0; i < off; i++) out[i] = in[i];
  out[off] = bpm;
  for (size_t i = off + (has ? 1 : 0); i < len; i++) out[i + (has ? 0 : 1)] = in[i];
  f |= (1 << 8);
  out[0] = f & 0xFF;
  out[1] = f >> 8;
  return n;
}

size_t withIncline(const uint8_t* in, size_t len, float inclinePct, uint8_t* out, size_t maxLen) {
  TreadmillData t;
  if (len < 2 || !parseTreadmillData(in, len, t)) return 0;
  uint16_t f = t.flags;
  size_t off = 2;
  if (!(f & (1 << 0))) off += 2;
  if (f & (1 << 1)) off += 2;
  if (f & (1 << 2)) off += 3;
  bool has = (f & (1 << 3)) != 0;
  size_t n = has ? len : len + 4;
  if (n > maxLen || off + (has ? 4 : 0) > len) return 0;
  if (in != out) {
    for (size_t i = 0; i < off; i++) out[i] = in[i];
    for (size_t i = off + (has ? 4 : 0); i < len; i++) out[i + (has ? 0 : 4)] = in[i];
  } else if (!has) {
    for (size_t i = len; i > off; i--) out[i + 3] = out[i - 1];
  }
  int16_t inc10 = (int16_t)lroundf(inclinePct * 10.0f);
  int16_t ramp10 = (int16_t)lroundf(atanf(inclinePct / 100.0f) * (1800.0f / 3.14159265f));
  out[off] = (uint8_t)((uint16_t)inc10 & 0xFF);
  out[off + 1] = (uint8_t)((uint16_t)inc10 >> 8);
  out[off + 2] = (uint8_t)((uint16_t)ramp10 & 0xFF);
  out[off + 3] = (uint8_t)((uint16_t)ramp10 >> 8);
  f |= (1 << 3);
  out[0] = f & 0xFF;
  out[1] = f >> 8;
  return n;
}

size_t withPower(const uint8_t* in, size_t len, int16_t forceN, int16_t powerW, uint8_t* out, size_t maxLen) {
  TreadmillData t;
  if (len < 2 || !parseTreadmillData(in, len, t) || (t.flags & (1 << 12))) return 0;
  uint16_t f = t.flags;
  // the force/power field (bit 12) comes last: its offset = size of all fields before it
  static const uint8_t kSize[12] = {2, 2, 3, 4, 4, 1, 1, 5, 1, 1, 2, 2};
  size_t off = 2;
  for (int b = 0; b < 12; b++) {
    bool present = b == 0 ? !(f & 1) : (f & (1 << b));
    if (present) off += kSize[b];
  }
  if (off > len || off + 4 > maxLen) return 0;
  for (size_t i = 0; i < off; i++) out[i] = in[i];
  out[off] = forceN & 0xFF;
  out[off + 1] = (uint16_t)forceN >> 8;
  out[off + 2] = powerW & 0xFF;
  out[off + 3] = (uint16_t)powerW >> 8;
  f |= (1 << 12);
  out[0] = f & 0xFF;
  out[1] = f >> 8;
  return off + 4;
}

bool parseSpeedRange(const uint8_t* d, size_t len, float& minKmh, float& maxKmh, float& stepKmh) {
  Reader r{d, len};
  minKmh = r.u16() / 100.0f;
  maxKmh = r.u16() / 100.0f;
  stepKmh = r.u16() / 100.0f;
  return r.ok;
}

bool parseInclineRange(const uint8_t* d, size_t len, float& minPct, float& maxPct, float& stepPct) {
  Reader r{d, len};
  minPct = r.s16() / 10.0f;
  maxPct = r.s16() / 10.0f;
  stepPct = r.u16() / 10.0f;
  return r.ok;
}

bool parseFeatures(const uint8_t* d, size_t len, Features& out) {
  Reader r{d, len};
  out.machine = r.u32();
  out.targets = r.u32();
  return r.ok;
}

const char* machineStatusName(uint8_t op) {
  switch (op) {
    case 0x01: return "reset";
    case 0x02: return "stopped or paused by user";
    case 0x03: return "stopped by safety key";
    case 0x04: return "started or resumed by user";
    case 0x05: return "target speed changed";
    case 0x06: return "target incline changed";
    case 0x07: return "target resistance changed";
    case 0x08: return "target power changed";
    case 0x09: return "target heart rate changed";
    case 0xFF: return "control permission lost";
    default: return "other";
  }
}

const char* trainingStatusName(uint8_t s) {
  switch (s) {
    case 0x00: return "other";
    case 0x01: return "idle";
    case 0x02: return "warming up";
    case 0x03: return "low intensity interval";
    case 0x04: return "high intensity interval";
    case 0x05: return "recovery interval";
    case 0x06: return "isometric";
    case 0x07: return "heart rate control";
    case 0x08: return "fitness test";
    case 0x09: return "speed below control region";
    case 0x0A: return "speed above control region";
    case 0x0B: return "cool down";
    case 0x0C: return "watt control";
    case 0x0D: return "manual mode";
    case 0x0E: return "pre-workout";
    case 0x0F: return "post-workout";
    default: return "unknown";
  }
}

size_t formatTreadmillData(const TreadmillData& t, char* out, size_t cap) {
  if (cap == 0) return 0;
  size_t n = 0;
  out[0] = '\0';
  auto add = [&](const char* fmt, double a, double b = 0) {
    if (n >= cap) return;
    int w = snprintf(out + n, cap - n, fmt, a, b);
    if (w > 0) n += (size_t)w < cap - n ? (size_t)w : cap - n - 1;
  };
  if (t.hasSpeed) add("%.2f km/h ", t.speedKmh);
  if (t.hasAvgSpeed) add("avg %.2f km/h ", t.avgSpeedKmh);
  if (t.hasIncline) add("incline %.1f%% ramp %.1f deg ", t.inclinePct, t.rampDeg);
  if (t.hasDistance) add("%.0f m ", (double)t.distanceM);
  if (t.hasElevation) add("elev +%.1f/-%.1f m ", t.elevGainPosM / 10.0, t.elevGainNegM / 10.0);
  if (t.hasPace) add("pace %.1f km/min ", t.paceKmMin);
  if (t.hasEnergy) {
    // 0xFFFF / 0xFF mean "not available" in FTMS
    if (t.kcalPerHour == 0xFFFF) add("%.0f kcal ", (double)t.kcalTotal);
    else add("%.0f kcal (%.0f/h) ", (double)t.kcalTotal, (double)t.kcalPerHour);
  }
  if (t.hasHeartRate) add("HR %.0f ", (double)t.heartRate);
  if (t.hasMet) add("MET %.1f ", t.met);
  if (t.hasElapsed) add("%.0f s ", (double)t.elapsedS);
  if (t.hasRemaining) add("remaining %.0f s ", (double)t.remainingS);
  if (t.hasForcePower) add("force %.0f N power %.0f W ", (double)t.forceN, (double)t.powerW);
  if (n > 0 && out[n - 1] == ' ') out[--n] = '\0';
  return n;
}

}  // namespace ftms
