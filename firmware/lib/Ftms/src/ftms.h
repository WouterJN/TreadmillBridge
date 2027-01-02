#pragma once
// Bluetooth SIG Fitness Machine Service (FTMS, 0x1826), treadmill parts.
// Decoding only, plain C++ so it can be unit-tested on a laptop.

#include <stddef.h>
#include <stdint.h>

namespace ftms {

// Characteristic UUIDs (16-bit)
constexpr uint16_t UUID_SERVICE = 0x1826;
constexpr uint16_t UUID_FEATURE = 0x2ACC;          // read
constexpr uint16_t UUID_TREADMILL_DATA = 0x2ACD;   // notify
constexpr uint16_t UUID_TRAINING_STATUS = 0x2AD3;  // notify/read
constexpr uint16_t UUID_SPEED_RANGE = 0x2AD4;      // read
constexpr uint16_t UUID_INCLINE_RANGE = 0x2AD5;    // read
constexpr uint16_t UUID_CONTROL_POINT = 0x2AD9;    // write/indicate - NOT used in stage 1
constexpr uint16_t UUID_MACHINE_STATUS = 0x2ADA;   // notify

struct TreadmillData {
  uint16_t flags = 0;
  bool hasSpeed = false;      float speedKmh = 0;       // 0.01 km/h
  bool hasAvgSpeed = false;   float avgSpeedKmh = 0;
  bool hasDistance = false;   uint32_t distanceM = 0;   // uint24, metres
  bool hasIncline = false;    float inclinePct = 0;     // 0.1 %
                              float rampDeg = 0;        // 0.1 deg
  bool hasElevation = false;  uint16_t elevGainPosM = 0; uint16_t elevGainNegM = 0;  // 0.1 m
  bool hasPace = false;       float paceKmMin = 0;      // 0.1 km/min
  bool hasAvgPace = false;    float avgPaceKmMin = 0;
  bool hasEnergy = false;     uint16_t kcalTotal = 0; uint16_t kcalPerHour = 0; uint8_t kcalPerMin = 0;
  bool hasHeartRate = false;  uint8_t heartRate = 0;
  bool hasMet = false;        float met = 0;            // 0.1
  bool hasElapsed = false;    uint16_t elapsedS = 0;
  bool hasRemaining = false;  uint16_t remainingS = 0;
  bool hasForcePower = false; int16_t forceN = 0; int16_t powerW = 0;
};

// Treadmill Data (0x2ACD). Returns false if the packet is shorter than its flags say.
bool parseTreadmillData(const uint8_t* d, size_t len, TreadmillData& out);

// Some treadmills split their data over two packets, one with the speed and one without ("more data"). feed() gives
// what is known now: the packet itself, completed with the last other part (not older than 5 s).
class Merger {
 public:
  TreadmillData feed(const TreadmillData& t, uint32_t nowMs);
  void reset() { *this = Merger(); }

 private:
  struct Part {
    TreadmillData data;
    uint32_t at = 0;
    bool have = false;
  };
  static void take(TreadmillData& to, const TreadmillData& p);  // the fields that are missing in to
  Part main_, rest_;
};

// Supported Speed Range (0x2AD4): km/h.
bool parseSpeedRange(const uint8_t* d, size_t len, float& minKmh, float& maxKmh, float& stepKmh);

// Supported Inclination Range (0x2AD5): percent.
bool parseInclineRange(const uint8_t* d, size_t len, float& minPct, float& maxPct, float& stepPct);

// Fitness Machine Feature (0x2ACC): two 32-bit fields.
struct Features {
  uint32_t machine = 0;
  uint32_t targets = 0;
  bool canSetSpeed() const { return targets & (1u << 0); }
  bool canSetIncline() const { return targets & (1u << 1); }
};
bool parseFeatures(const uint8_t* d, size_t len, Features& out);

// Human-readable names, for the log.
const char* machineStatusName(uint8_t opcode);   // first byte of 0x2ADA
const char* trainingStatusName(uint8_t status);  // second byte of 0x2AD3

// One-line summary of the fields that are present. Returns length.
size_t formatTreadmillData(const TreadmillData& t, char* out, size_t cap);

// Copies a Treadmill Data packet with its heart rate set to bpm: replaced when the packet has one, otherwise
// inserted (flag bit 8) if the result stays within maxLen. Returns the new length, 0 if the packet is invalid
// or would not fit (then send the original).
size_t withHeartRate(const uint8_t* in, size_t len, uint8_t bpm, uint8_t* out, size_t maxLen);

// Copies a Treadmill Data packet with its inclination and ramp angle set to inclinePct (flag bit 3): replaced when
// the packet has one, otherwise inserted if the result stays within maxLen. Supports in-place (in == out).
// Returns the new length, 0 if the packet is invalid or would not fit (then send the original).
size_t withIncline(const uint8_t* in, size_t len, float inclinePct, uint8_t* out, size_t maxLen);

// Copies a Treadmill Data packet with "force on belt and power output" (flag bit 12) added. Returns the new
// length, 0 if the packet is invalid, already has power, or would not fit in maxLen (then send the original).
size_t withPower(const uint8_t* in, size_t len, int16_t forceN, int16_t powerW, uint8_t* out, size_t maxLen);

}  // namespace ftms
