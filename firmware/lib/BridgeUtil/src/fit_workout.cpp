#include "fit_workout.h"

#include <math.h>
#include <string.h>

#include "fit.h"

namespace bridge {

namespace {

const uint32_t kFitEpoch = 631065600;
const uint8_t ENUM = 0x00, STR = 0x07, U16 = 0x84, U32 = 0x86, U32Z = 0x8C;
const uint16_t FILE_ID = 0, WORKOUT = 26, WORKOUT_STEP = 27;
const uint8_t kNameLen = 32, kStepNameLen = 16;

// duration / target types and intensity (FIT profile)
const uint8_t DUR_TIME = 0, DUR_DISTANCE = 1, DUR_REPEAT = 6;
const uint8_t TGT_SPEED = 0, TGT_HR = 1, TGT_OPEN = 2;
const uint8_t INT_ACTIVE = 0, INT_REST = 1, INT_WARMUP = 2, INT_COOLDOWN = 3;

struct Out {
  std::vector<uint8_t>& b;
  void u8(uint8_t v) { b.push_back(v); }
  void u16(uint16_t v) { u8((uint8_t)v), u8((uint8_t)(v >> 8)); }
  void u32(uint32_t v) { u16((uint16_t)v), u16((uint16_t)(v >> 16)); }
  void str(const std::string& s, uint8_t n) {
    for (uint8_t i = 0; i < n; i++) u8(i + 1 < n && i < s.size() ? (uint8_t)s[i] : 0);
  }
  void def(uint8_t local, uint16_t global, const uint8_t* f, uint8_t nf) {
    u8(0x40 | local), u8(0), u8(0), u16(global), u8(nf);
    for (uint8_t i = 0; i < nf * 3; i++) u8(f[i]);
  }
};

bool same(const workout::Step& a, const workout::Step& b) {
  return a.durS == b.durS && a.distM == b.distM && a.speed0 == b.speed0 && a.speed1 == b.speed1 && a.incl0 == b.incl0 &&
         a.incl1 == b.incl1 && a.hr == b.hr && a.hrMax == b.hrMax;
}

// One entry of the folded list: a step, or "repeat the last `len` entries `times` times".
struct Item {
  int step;  // index into the program, -1 = repeat
  int len, times;
  Item(int s, int l, int t) : step(s), len(l), times(t) {}
};

// Greedy: at each position the block (1..8 steps) repeated most often (covering the most steps).
std::vector<Item> fold(const std::vector<workout::Step>& s) {
  std::vector<Item> out;
  size_t i = 0;
  while (i < s.size()) {
    size_t bestL = 1, bestR = 1;
    for (size_t L = 1; L <= 8 && i + 2 * L <= s.size(); L++) {
      size_t r = 1;
      while (i + (r + 1) * L <= s.size()) {
        bool eq = true;
        for (size_t k = 0; k < L && eq; k++) eq = same(s[i + k], s[i + r * L + k]);
        if (!eq) break;
        r++;
      }
      if (r >= 2 && r * L > bestR * bestL) bestL = L, bestR = r;
    }
    for (size_t k = 0; k < bestL; k++) out.push_back(Item((int)(i + k), 0, 0));
    if (bestR >= 2) out.push_back(Item(-1, (int)bestL, (int)bestR));
    i += bestL * bestR;
  }
  return out;
}

uint32_t mps1000(float kmh) { return (uint32_t)lroundf(kmh / 3.6f * 1000.0f); }

std::string inclText(const workout::Step& t) {
  if (t.incl0 == workout::kKeep) return "";
  char b[24];
  float i1 = t.incl1 == workout::kKeep ? t.incl0 : t.incl1;
  if (lroundf(t.incl0) == lroundf(i1)) snprintf(b, sizeof(b), "incline %ld%%", lroundf(t.incl0));
  else snprintf(b, sizeof(b), "incline %ld-%ld%%", lroundf(t.incl0), lroundf(i1));
  return b;
}

}  // namespace

bool fitWorkout(const workout::Program& p, uint32_t createdUtc, std::vector<uint8_t>& out, std::string& error) {
  std::vector<Item> items = fold(p.steps);
  if (items.empty()) {
    error = "the program has no steps";
    return false;
  }
  if (items.size() > kFitWorkoutMaxSteps) {
    error = "too many steps for a watch (" + std::to_string(items.size()) + ", at most " +
            std::to_string(kFitWorkoutMaxSteps) + ")";
    return false;
  }
  // The slowest speed among the steps in repeats = rest; first / last step warm-up / cool-down.
  float fastest = 0;
  for (const auto& t : p.steps)
    if (t.speed0 != workout::kKeep) fastest = fmaxf(fastest, fmaxf(t.speed0, t.speed1 == workout::kKeep ? t.speed0 : t.speed1));

  out.clear();
  out.resize(14);  // header, filled in at the end
  Out o{out};
  const uint8_t kFile[] = {0, 1, ENUM, 1, 2, U16, 2, 2, U16, 3, 4, U32Z, 4, 4, U32};
  o.def(0, FILE_ID, kFile, 5);
  o.u8(0), o.u8(5), o.u16(255), o.u16(1), o.u32(createdUtc ? createdUtc : 1), o.u32(createdUtc >= kFitEpoch ? createdUtc - kFitEpoch : 0xFFFFFFFFu);  // invalid: clock not set
  const uint8_t kWkt[] = {4, 1, ENUM, 11, 1, ENUM, 6, 2, U16, 8, kNameLen, STR};
  o.def(1, WORKOUT, kWkt, 4);
  o.u8(1), o.u8(1), o.u8(1), o.u16((uint16_t)items.size()), o.str(p.name.empty() ? "Treadmill" : p.name, kNameLen);
  const uint8_t kStep[] = {254, 2, U16, 0, kStepNameLen, STR, 1, 1, ENUM, 2, 4, U32, 3, 1, ENUM,
                           4, 4, U32, 5, 4, U32, 6, 4, U32, 7, 1, ENUM};
  o.def(2, WORKOUT_STEP, kStep, 9);
  for (size_t n = 0; n < items.size(); n++) {
    const Item& it = items[n];
    o.u8(2), o.u16((uint16_t)n);
    if (it.step < 0) {  // repeat: from message index n - len, `times` times in all
      o.str("", kStepNameLen);
      o.u8(DUR_REPEAT), o.u32((uint32_t)(n - it.len)), o.u8(TGT_OPEN), o.u32((uint32_t)it.times), o.u32(0), o.u32(0);
      o.u8(INT_ACTIVE);
      continue;
    }
    const workout::Step& t = p.steps[it.step];
    o.str(inclText(t), kStepNameLen);
    if (t.durS) o.u8(DUR_TIME), o.u32(t.durS * 1000);
    else o.u8(DUR_DISTANCE), o.u32(t.distM * 100);
    float s0 = t.speed0, s1 = t.speed1 == workout::kKeep ? t.speed0 : t.speed1;
    if (t.hr) {  // heart-rate range: values above 100 mean bpm + 100
      o.u8(TGT_HR), o.u32(0), o.u32((uint32_t)t.hr - 5 + 100), o.u32((uint32_t)t.hr + 5 + 100);
    } else if (s0 != workout::kKeep) {
      float lo = fminf(s0, s1), hi = fmaxf(s0, s1);
      o.u8(TGT_SPEED), o.u32(0), o.u32(mps1000(lo * 0.98f)), o.u32(mps1000(hi * 1.02f));
    } else {
      o.u8(TGT_OPEN), o.u32(0), o.u32(0), o.u32(0);
    }
    uint8_t intensity = INT_ACTIVE;
    bool inRepeat = false;
    for (size_t m = n + 1; m < items.size(); m++)
      if (items[m].step < 0) {
        inRepeat = (int)(m - n) <= items[m].len;
        break;
      }
    if (p.steps.size() >= 3 && it.step == 0 && !inRepeat) intensity = INT_WARMUP;
    else if (p.steps.size() >= 3 && it.step == (int)p.steps.size() - 1 && !inRepeat) intensity = INT_COOLDOWN;
    else if (inRepeat && !t.hr && s0 != workout::kKeep && fmaxf(s0, s1) < fastest * 0.8f) intensity = INT_REST;
    o.u8(intensity);
  }
  uint32_t data = (uint32_t)out.size() - 14;
  uint8_t h[14] = {14, 0x20, 0x54, 0x08, (uint8_t)data, (uint8_t)(data >> 8), (uint8_t)(data >> 16), (uint8_t)(data >> 24),
                   '.', 'F', 'I', 'T', 0, 0};
  uint16_t hc = fitCrc(0, h, 12);
  h[12] = (uint8_t)hc, h[13] = (uint8_t)(hc >> 8);
  memcpy(out.data(), h, 14);
  uint16_t c = fitCrc(0, out.data(), out.size());
  out.push_back((uint8_t)c), out.push_back((uint8_t)(c >> 8));
  return true;
}

}  // namespace bridge
