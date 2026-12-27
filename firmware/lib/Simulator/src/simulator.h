#pragma once
// A treadmill that only exists in memory (setting "simulator"): for trying the page, programs, Home Assistant and
// apps without a belt. Behaves like a FitShow treadmill: a countdown before the belt moves, a speed that ramps, and
// counters that go back to 0 after a stop; with or without a pause of its own (realPause). Plain C++, unit-tested.
#include <stddef.h>
#include <stdint.h>

namespace simulator {

constexpr float kMaxKmh = 20.0f, kMinKmh = 1.0f;
constexpr int kMaxIncline = 15;
constexpr uint32_t kCountdownMs = 3000;

class Treadmill {
 public:
  // State numbers as in FitShow: 0 stopped, 2 countdown, 3 running, 4 slowing down to a stop or pause, 10 paused.
  uint8_t state = 0;
  float kmh = 0, incline = 0;
  float seconds = 0, meters = 0, kcal = 0, steps = 0;
  float hr = 70;  // of the simulated runner: follows speed and incline with a delay
  // A pause keeps the counters and a start continues them; a second pause command before the belt stands still ends
  // the workout. False: a pause is a stop.
  bool realPause = false;

  // A FitShow control payload (53 ..), as control.cpp sends it. False = not understood.
  bool control(const uint8_t* p, size_t len);
  // A button on the simulated console: start, stop, faster, slower, up, down. False = unknown.
  bool button(const char* name);
  void tick(uint32_t ms);

 private:
  float targetKmh_ = kMinKmh, targetIncline_ = 0;
  uint32_t countdown_ = 0;
  bool pausing_ = false;  // state 4 ends in a pause
  void start();
  void stop();
  void pause();
  void target(float kmh, float incline);
};

}  // namespace simulator
