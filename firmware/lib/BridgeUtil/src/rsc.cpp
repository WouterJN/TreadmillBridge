#include "rsc.h"

namespace bridge {

size_t rscMeasurement(float kmh, uint8_t cadence, bool haveDistance, uint32_t distanceM, uint8_t* out) {
  if (kmh < 0) kmh = 0;
  uint32_t speed = (uint32_t)(kmh / 3.6f * 256.0f + 0.5f);
  if (speed > 0xFFFF) speed = 0xFFFF;
  size_t n = 0;
  out[n++] = (uint8_t)((haveDistance ? 0x02 : 0x00) | (kmh >= kRunningFromKmh ? 0x04 : 0x00));
  out[n++] = speed & 0xFF;
  out[n++] = speed >> 8;
  out[n++] = cadence;
  if (haveDistance) {
    uint32_t dm = distanceM * 10;
    for (int i = 0; i < 4; i++) out[n++] = (dm >> (8 * i)) & 0xFF;
  }
  return n;
}

uint8_t CadenceMeter::update(uint32_t steps, uint32_t nowMs) {
  int last = (head_ + kSlots - 1) % kSlots;
  if (n_ > 0 && steps < steps_[last]) n_ = 0;  // counter reset (new workout)
  steps_[head_] = steps;
  ms_[head_] = nowMs;
  head_ = (head_ + 1) % kSlots;
  if (n_ < kSlots) n_++;
  if (n_ < 3) return 0;
  int oldest = (head_ + kSlots - n_) % kSlots;
  uint32_t dSteps = steps - steps_[oldest];
  uint32_t dMs = nowMs - ms_[oldest];
  if (!dMs || !dSteps) return 0;
  uint32_t spm = (dSteps * 60000UL + dMs / 2) / dMs;
  return spm > 255 ? 255 : (uint8_t)spm;
}

}  // namespace bridge
