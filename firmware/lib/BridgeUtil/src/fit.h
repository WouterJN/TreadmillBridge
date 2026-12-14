#pragma once
// FIT (Garmin's binary activity format) for one treadmill workout, streamed: header, file_id, start event, one
// record per sample, stop event, lap, session, activity, CRC. Running/treadmill or walking/indoor walking.
// Garmin Connect, Apple Health (via apps), TrainingPeaks, Coros, Runalyze and others import it.
#include <stddef.h>
#include <stdint.h>

#include <functional>

#include "tcx.h"  // TcxLap / TcxPoint: the same workout data

namespace bridge {

uint16_t fitCrc(uint16_t crc, const uint8_t* p, size_t n);

class FitWriter {
 public:
  using Sink = std::function<void(const uint8_t*, size_t)>;
  // nPoints: the number of point() calls that will follow (the header holds the data size).
  // tzOffsetS: local time minus UTC, for the activity's local timestamp.
  FitWriter(Sink sink, const TcxLap& lap, bool walk, uint32_t nPoints, int32_t tzOffsetS, bool withHeader = true);
  void point(const TcxPoint& p, int8_t incline);  // incline in %
  void finish();  // stop event, lap, session, activity, CRC
  static uint32_t dataSize(uint32_t nPoints);
  static uint32_t fileSize(uint32_t nPoints) { return 14 + dataSize(nPoints) + 2; }

 private:
  void put(const uint8_t* p, size_t n);
  void u8(uint8_t v) { put(&v, 1); }
  void u16(uint16_t v);
  void u32(uint32_t v);
  void def(uint8_t local, uint16_t global, const uint8_t* fields, uint8_t nFields);
  void header(uint32_t dataSize);
  void event(uint32_t ts, uint8_t type);
  Sink sink_;
  TcxLap lap_;
  bool walk_;
  int32_t tz_;
  uint16_t crc_ = 0;
  uint32_t size_ = 0;
  uint32_t lastTs_ = 0;
};

}  // namespace bridge
