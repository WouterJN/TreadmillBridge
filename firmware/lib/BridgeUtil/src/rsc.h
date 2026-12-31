#pragma once
// Bluetooth "Running Speed and Cadence" (RSC, service 0x1814): how running footpods talk to sports watches.
// Measurement 0x2A53: flags | speed uint16 (1/256 m/s) | cadence uint8 (one leg, /min) | [total distance uint32 (0.1 m)]
//   flags bit 1 = total distance present, bit 2 = running (else walking)
// Feature 0x2A54: bit 1 = total distance supported.
#include <stddef.h>
#include <stdint.h>

namespace bridge {

constexpr float kRunningFromKmh = 7.0f;  // RSC "running" flag from this speed on (walking below)

// The cadence for a measurement: watches count one leg and show the double.
inline uint8_t rscCadence(uint8_t stepsPerMin) { return (uint8_t)((stepsPerMin + 1) / 2); }

// Builds a measurement into out (at least 8 bytes). Returns its length.
size_t rscMeasurement(float kmh, uint8_t cadence, bool haveDistance, uint32_t distanceM, uint8_t* out);

// Steps per minute from a growing step counter (the treadmill's), averaged over the last ~10 s.
class CadenceMeter {
 public:
  // steps: the counter now; nowMs: time. Returns the cadence (0 when the counter stands still or went back).
  uint8_t update(uint32_t steps, uint32_t nowMs);
  void reset() { n_ = 0; }

 private:
  static constexpr int kSlots = 11;  // one sample per second
  uint32_t steps_[kSlots] = {0}, ms_[kSlots] = {0};
  int n_ = 0, head_ = 0;
};

}  // namespace bridge
