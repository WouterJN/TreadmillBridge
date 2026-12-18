#pragma once
// Workout programs run by the bridge itself (no phone needed): a list of steps, each with a length (time or
// distance) and a speed / incline target, a ramp, or a heart-rate target. Plain C++ so it can be unit-tested.
//
// Formats:
//  - the bridge's own text format (see parseText below; the web page also turns GPX routes into it)
//  - Zwift workout files (.zwo): power is a fraction of the threshold speed (setting)
//  - workout lists of <row duration="00:05:00" speed="8" inclination="1"/> lists
// The runner only computes targets; the firmware sends them through control.cpp (limits, STOP and auto-stop apply).

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace workout {

constexpr float kKeep = -1000.0f;  // "do not change" (speed or incline)
constexpr size_t kMaxSteps = 600;

// Asked before the step list grows, with the size of the one block it needs. The firmware checks its free memory
// here, so a long program on a busy bridge is refused instead of crashing it. nullptr = no check.
extern bool (*roomFor)(size_t bytes);

struct Step {
  uint32_t durS = 0;   // time-based length; 0 = distance-based
  uint32_t distM = 0;  // distance-based length
  float speed0 = kKeep, speed1 = kKeep;  // km/h at the start / end of the step (equal = steady); kKeep = keep
  float incl0 = kKeep, incl1 = kKeep;    // % (same)
  uint8_t hr = 0;      // heart-rate target: the speed follows it (speed0 = start speed)
  float hrMax = 0;     // highest speed in heart-rate mode (0 = the bridge's limit)
};

struct Program {
  std::string name;
  std::vector<Step> steps;
  uint32_t totalS = 0;  // sum of the time-based steps
  uint32_t totalM = 0;  // sum of the distance-based steps
};

// Own text format, one step per line ('#' starts a comment):
//   name: Easy intervals
//   5:00 6            5 minutes at 6 km/h (incline unchanged)
//   10:00 8.5 2       incline 2 %
//   2:00 6-9          speed ramp from 6 to 9 km/h
//   400m 12 1         distance: 400 m (also 1.5km); time also as 90s, 5min, 1:02:30
//   200m - 3.5        "-" keeps the current speed (GPX routes: only the incline changes)
//   20:00 hr 140      speed follows the heart rate (140 bpm); "hr 140 max 9" caps the speed
//   repeat 4          ... lines ... end   (nesting allowed)
// Returns false with error = "line N: ..." on a mistake.
bool parseText(const std::string& text, Program& out, std::string& error);

// Zwift workout (.zwo). thresholdKmh: the speed that "Power 1.0" (100 %) means.
bool parseZwo(const std::string& xml, float thresholdKmh, Program& out, std::string& error);

// Picks the format by content (XML with <workout_file> / <row>, otherwise text).
bool parse(const std::string& text, float thresholdKmh, Program& out, std::string& error);

// Heart-rate control: the next speed for a target, given the heart rate now (call every kHrEveryS seconds).
constexpr uint32_t kHrEveryS = 10;
float hrNextSpeed(float speed, int hr, int target, float maxSpeed);

// Estimated running / walking power (W) on a treadmill: mass x speed x (cost of moving + climbing).
float runningPowerW(float kmh, float gradePct, float kg);

// Steps through a program. Call tick() regularly, only while the belt runs (pauses stop the clock).
class Runner {
 public:
  void begin(const Program* p, float currentSpeed, float currentIncline);
  // dtMs since the last tick; beltKmh = reported speed (for distance steps and "keep");
  // hr = fresh heart rate (0 = none); maxSpeed = the bridge's limit.
  void tick(uint32_t dtMs, float beltKmh, int hr, float maxSpeed);
  void skip();  // to the next step
  bool done() const { return done_; }
  size_t index() const { return idx_; }
  float speed() const { return speed_; }      // target now (0.1 km/h steps)
  float incline() const { return incl_; }     // target now (whole %)
  uint32_t stepLeftS() const;                 // time-based steps: seconds left
  uint32_t stepLeftM() const;                 // distance-based steps: metres left
  uint32_t elapsedS() const { return (uint32_t)(totalMs_ / 1000); }
  float distanceM() const { return dist_; }
  bool hrMode() const;

 private:
  void enter(size_t i);
  void compute();
  const Program* p_ = nullptr;
  size_t idx_ = 0;
  bool done_ = true;
  uint64_t stepMs_ = 0, totalMs_ = 0;
  float stepDist_ = 0, dist_ = 0;
  float speed_ = 0, incl_ = 0;
  uint32_t hrMs_ = 0;
};

}  // namespace workout
