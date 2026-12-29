#pragma once
// TCX (Garmin Training Center XML) for one treadmill workout: header, one line per sample, footer.
// Uploads as a manual "Running" activity to Strava, Garmin Connect and others.
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace bridge {

struct TcxLap {
  uint32_t start = 0;     // epoch (UTC)
  uint32_t timeS = 0;     // total time
  uint32_t distM = 0;
  uint16_t maxSpeed100 = 0;  // km/h * 100
  uint32_t kcal = 0;
  uint32_t steps = 0;
  uint16_t ascentM = 0;   // total elevation gain in m (0 = none / flat)
  uint8_t avgHr = 0, maxHr = 0;  // 0 = no heart rate
};

struct TcxPoint {
  uint32_t t = 0;         // seconds since the start
  double distM = 0;       // written with 0.1 m
  double altM = 0;        // cumulative elevation gain in m
  uint16_t speed100 = 0;  // km/h * 100
  uint8_t hr = 0;         // 0 = none
  bool hasAlt = false;    // write AltitudeMeters when the workout climbed
};

std::string isoUtc(uint32_t epoch);  // 2026-12-08T10:19:04Z
std::string tcxHead(const TcxLap& lap);
constexpr size_t kTcxPointMax = 320;  // longest sample
size_t tcxPoint(const TcxLap& lap, const TcxPoint& p, char* out);  // returns the length; out: kTcxPointMax bytes
std::string tcxTail(const TcxLap& lap);

}  // namespace bridge
