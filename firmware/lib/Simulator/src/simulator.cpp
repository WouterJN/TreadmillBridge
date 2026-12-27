#include "simulator.h"

#include <string.h>

#include "fitshow.h"

namespace simulator {

namespace {
float limit(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float toward(float v, float goal, float step) {
  return v < goal ? (v + step > goal ? goal : v + step) : (v - step < goal ? goal : v - step);
}
}  // namespace

void Treadmill::start() {
  if (state != 0 && state != fitshow::STATE_PAUSED) return;
  if (state == 0) seconds = meters = kcal = steps = 0;
  state = 2;
  countdown_ = kCountdownMs;
  targetKmh_ = kMinKmh;
}

void Treadmill::stop() {
  if (state == 2 || state == fitshow::STATE_PAUSED) state = 0;
  if (state == 3) state = 4;
  pausing_ = false;
  targetIncline_ = 0;
}

void Treadmill::pause() {
  if (!realPause || state != 3) return stop();
  state = 4;
  pausing_ = true;
}

void Treadmill::target(float kmhWanted, float inclineWanted) {
  if (state != 3) return;  // like the real one: ignored during the countdown and while stopping
  targetKmh_ = limit(kmhWanted, kMinKmh, kMaxKmh);
  targetIncline_ = limit(inclineWanted, 0, kMaxIncline);
}

bool Treadmill::control(const uint8_t* p, size_t len) {
  if (len < 2 || p[0] != fitshow::CMD_CONTROL) return false;
  switch (p[1]) {
    case 0x00: return true;  // user data
    case fitshow::CTRL_START: start(); return true;
    case 0x02:
      if (len < 4) return false;
      target(p[2] / 10.0f, (int8_t)p[3]);
      return true;
    case fitshow::CTRL_STOP: stop(); return true;
    case fitshow::CTRL_PAUSE: pause(); return true;
    default: return false;
  }
}

bool Treadmill::button(const char* name) {
  if (!strcmp(name, "start")) start();
  else if (!strcmp(name, "stop")) stop();
  else if (!strcmp(name, "faster")) target(targetKmh_ + 0.5f, targetIncline_);
  else if (!strcmp(name, "slower")) target(targetKmh_ - 0.5f, targetIncline_);
  else if (!strcmp(name, "up")) target(targetKmh_, targetIncline_ + 1);
  else if (!strcmp(name, "down")) target(targetKmh_, targetIncline_ - 1);
  else return false;
  return true;
}

void Treadmill::tick(uint32_t ms) {
  const float s = ms / 1000.0f;
  if (state == 2) {
    if (countdown_ > ms) {
      countdown_ -= ms;
    } else {
      state = 3;
      kmh = kMinKmh;
    }
  } else if (state == 3) {
    kmh = toward(kmh, targetKmh_, 1.0f * s);  // 1 km/h per second
  } else if (state == 4) {
    kmh = toward(kmh, 0, 0.7f * s);  // a stop from a high speed takes a while
    if (kmh <= 0) {
      state = pausing_ ? fitshow::STATE_PAUSED : 0;
      if (!pausing_) seconds = meters = kcal = steps = 0;
    }
  }
  incline = toward(incline, targetIncline_, 0.5f * s);
  if (state == 3 || state == 4) {
    seconds += s;
    meters += kmh / 3.6f * s;
    kcal += 75 * kmh / 3600.0f * s;                     // about 1 kcal per kg per km, 75 kg
    steps += (kmh < 7 ? 80 + kmh * 7 : 150 + kmh * 1.5f) / 60.0f * s;
  }
  float goal = limit(70 + kmh * 7.5f + (kmh > 0 ? incline * 3 : 0), 70, 190);
  hr += (goal - hr) * limit(s / 30.0f, 0, 1);  // about half a minute behind
}

}  // namespace simulator
