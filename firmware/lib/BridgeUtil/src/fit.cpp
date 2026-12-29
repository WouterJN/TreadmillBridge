#include "fit.h"

namespace bridge {

namespace {

const uint32_t kFitEpoch = 631065600;  // 1989-12-31 00:00 UTC
// base types
const uint8_t ENUM = 0x00, U8 = 0x02, S16 = 0x83, U16 = 0x84, U32 = 0x86, U32Z = 0x8C;
// global message numbers
const uint16_t FILE_ID = 0, SESSION = 18, LAP = 19, RECORD = 20, EVENT = 21, ACTIVITY = 34;
// local message types
const uint8_t L_FILE = 0, L_EVENT = 1, L_RECORD = 2, L_LAP = 3, L_SESSION = 4, L_ACTIVITY = 5;

// field definitions: number, size, base type
const uint8_t kFileId[] = {0, 1, ENUM, 1, 2, U16, 2, 2, U16, 3, 4, U32Z, 4, 4, U32};
const uint8_t kEvent[] = {253, 4, U32, 0, 1, ENUM, 1, 1, ENUM};
const uint8_t kRecord[] = {253, 4, U32, 5, 4, U32, 6, 2, U16, 3, 1, U8, 9, 2, S16, 2, 2, U16};
const uint8_t kLap[] = {253, 4, U32, 2, 4, U32, 7, 4, U32, 8, 4, U32, 9, 4, U32, 10, 4, U32, 11, 2, U16, 13, 2, U16,
                        14, 2, U16, 21, 2, U16, 15, 1, U8, 16, 1, U8, 0, 1, ENUM, 1, 1, ENUM, 25, 1, ENUM, 39, 1, ENUM};
const uint8_t kSession[] = {253, 4, U32, 2, 4, U32, 7, 4, U32, 8, 4, U32, 9, 4, U32, 10, 4, U32, 11, 2, U16,
                            14, 2, U16, 15, 2, U16, 22, 2, U16, 25, 2, U16, 26, 2, U16, 16, 1, U8, 17, 1, U8, 0, 1, ENUM,
                            1, 1, ENUM, 5, 1, ENUM, 6, 1, ENUM};
const uint8_t kActivity[] = {253, 4, U32, 0, 4, U32, 1, 2, U16, 2, 1, ENUM, 3, 1, ENUM, 4, 1, ENUM, 5, 4, U32};

uint16_t mps1000(uint32_t speed100) { return (uint16_t)(speed100 * 10.0 / 3.6 + 0.5); }  // km/h*100 -> m/s*1000

}  // namespace

uint16_t fitCrc(uint16_t crc, const uint8_t* p, size_t n) {
  static const uint16_t t[16] = {0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
                                 0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400};
  for (size_t i = 0; i < n; i++) {
    uint16_t x = t[crc & 0xF];
    crc = (crc >> 4) & 0x0FFF;
    crc = crc ^ x ^ t[p[i] & 0xF];
    x = t[crc & 0xF];
    crc = (crc >> 4) & 0x0FFF;
    crc = crc ^ x ^ t[(p[i] >> 4) & 0xF];
  }
  return crc;
}

FitWriter::FitWriter(Sink sink, const TcxLap& lap, bool walk, uint32_t nPoints, int32_t tzOffsetS, bool withHeader)
    : sink_(sink), lap_(lap), walk_(walk), tz_(tzOffsetS) {
  if (withHeader) header(dataSize(nPoints));
  def(L_FILE, FILE_ID, kFileId, sizeof(kFileId) / 3);
  u8(L_FILE);
  u8(4);      // type: activity
  u16(255);   // manufacturer: development
  u16(1);     // product
  u32(lap.start ? lap.start : 1);  // serial number (uint32z: not 0)
  u32(lap.start - kFitEpoch);      // time created
  def(L_EVENT, EVENT, kEvent, sizeof(kEvent) / 3);
  event(lap.start - kFitEpoch, 0);  // timer start
  def(L_RECORD, RECORD, kRecord, sizeof(kRecord) / 3);
}

void FitWriter::put(const uint8_t* p, size_t n) {
  crc_ = fitCrc(crc_, p, n);
  size_ += n;
  if (sink_) sink_(p, n);
}

void FitWriter::u16(uint16_t v) {
  uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
  put(b, 2);
}

void FitWriter::u32(uint32_t v) {
  uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
  put(b, 4);
}

void FitWriter::header(uint32_t dataSize) {
  uint8_t h[14] = {14, 0x20, 0x54, 0x08, 0, 0, 0, 0, '.', 'F', 'I', 'T', 0, 0};  // protocol 2.0, profile 21.32
  h[4] = (uint8_t)dataSize;
  h[5] = (uint8_t)(dataSize >> 8);
  h[6] = (uint8_t)(dataSize >> 16);
  h[7] = (uint8_t)(dataSize >> 24);
  uint16_t c = fitCrc(0, h, 12);
  h[12] = (uint8_t)c;
  h[13] = (uint8_t)(c >> 8);
  put(h, 14);
}

void FitWriter::def(uint8_t local, uint16_t global, const uint8_t* fields, uint8_t nFields) {
  u8(0x40 | local);
  u8(0);  // reserved
  u8(0);  // little endian
  u16(global);
  u8(nFields);
  put(fields, (size_t)nFields * 3);
}

void FitWriter::event(uint32_t ts, uint8_t type) {
  u8(L_EVENT);
  u32(ts);
  u8(0);  // event: timer
  u8(type);
}

void FitWriter::point(const TcxPoint& p, int8_t incline) {
  uint32_t ts = lap_.start + p.t - kFitEpoch;
  lastTs_ = ts;
  u8(L_RECORD);
  u32(ts);
  u32((uint32_t)(p.distM * 100 + 0.5));
  u16(mps1000(p.speed100));
  u8(p.hr ? p.hr : 0xFF);
  u16((uint16_t)(int16_t)(incline * 100));  // grade, %
  u16(p.hasAlt ? (uint16_t)(((p.altM > 0 ? p.altM : 0) + 500.0) * 5.0 + 0.5) : (uint16_t)0xFFFF);  // altitude: (m + 500) * 5
}

void FitWriter::finish() {
  uint32_t end = lap_.start + lap_.timeS - kFitEpoch;
  if (end < lastTs_) end = lastTs_;
  uint32_t startTs = lap_.start - kFitEpoch;
  uint32_t ms = lap_.timeS * 1000;
  uint16_t avg = lap_.timeS ? (uint16_t)(lap_.distM * 1000.0 / lap_.timeS + 0.5) : 0;
  uint16_t mx = mps1000(lap_.maxSpeed100);
  uint16_t ascent = lap_.ascentM > 0xFFFE ? 0xFFFE : lap_.ascentM;
  uint8_t sport = walk_ ? 11 : 1, sub = walk_ ? 27 : 1;  // walking/indoor walking, running/treadmill
  uint8_t ahr = lap_.avgHr ? lap_.avgHr : 0xFF, mhr = lap_.maxHr ? lap_.maxHr : 0xFF;
  uint16_t kcal = lap_.kcal > 0xFFFE ? 0xFFFE : (uint16_t)lap_.kcal;
  uint32_t cycles = lap_.steps ? lap_.steps / 2 : 0xFFFFFFFF;  // running cycles = strides

  event(end, 4);  // timer stop all

  def(L_LAP, LAP, kLap, sizeof(kLap) / 3);
  u8(L_LAP);
  u32(end);
  u32(startTs);
  u32(ms);
  u32(ms);
  u32(lap_.distM * 100);
  u32(cycles);
  u16(kcal);
  u16(avg);
  u16(mx);
  u16(ascent);
  u8(ahr);
  u8(mhr);
  u8(9);  // event: lap
  u8(1);  // stop
  u8(sport);
  u8(sub);

  def(L_SESSION, SESSION, kSession, sizeof(kSession) / 3);
  u8(L_SESSION);
  u32(end);
  u32(startTs);
  u32(ms);
  u32(ms);
  u32(lap_.distM * 100);
  u32(cycles);
  u16(kcal);
  u16(avg);
  u16(mx);
  u16(ascent);
  u16(0);  // first lap index
  u16(1);  // number of laps
  u8(ahr);
  u8(mhr);
  u8(8);  // event: session
  u8(1);  // stop
  u8(sport);
  u8(sub);

  def(L_ACTIVITY, ACTIVITY, kActivity, sizeof(kActivity) / 3);
  u8(L_ACTIVITY);
  u32(end);
  u32(ms);
  u16(1);   // sessions
  u8(0);    // manual
  u8(26);   // event: activity
  u8(1);    // stop
  u32(end + tz_);  // local time

  uint16_t c = crc_;
  uint8_t b[2] = {(uint8_t)c, (uint8_t)(c >> 8)};
  if (sink_) sink_(b, 2);
  size_ += 2;
}

uint32_t FitWriter::dataSize(uint32_t nPoints) {
  TcxLap lap;
  lap.start = kFitEpoch + 1;
  FitWriter w(nullptr, lap, false, nPoints, 0, false);
  TcxPoint p;
  for (uint32_t i = 0; i < nPoints; i++) w.point(p, 0);
  w.finish();
  return w.size_ - 2;  // without the file CRC
}

}  // namespace bridge
