#pragma once
#include <Arduino.h>

// CONTROL: start / set speed / stop the belt for the web page, Home Assistant and programs, with the limits from
// the settings (defaults in include/config.h):
//  - optional arming (setting require_arm): START only within a short time after "Arm"; a running belt keeps running
//  - speed and incline are clamped to the configured maximums, never above the treadmill's own range
//  - automatic stop: heartbeat lost (only with auto-stop on), max run time (if set), overspeed
//  - stop is always allowed, without login or arming
// The treadmill's own safety key and console stop button always remain the real safety.

void controlLoop();

void controlArm();
void controlDisarm();    // also stops the belt if the bridge started it
void controlHeartbeat(); // the controlling page/script must call this regularly

// proto: "fitshow", "ftms" or "" (= FitShow if available, else FTMS)
bool controlStart(const String& proto, float speedKmh, String& error);
// Only while paused (by the bridge, or at the console): same arming rule as START; the treadmill keeps its counters.
bool controlResume(String& error);
// Also works during a workout started from an app connected to the bridge: then it sends FitShow 53 02 directly.
// fromProgram: a workout program on the bridge (does not count as a heartbeat for the auto-stop).
bool controlSetTarget(float speedKmh, int incline, String& error, bool fromProgram = false);
bool controlReported(float& speedKmh, int& incline);  // what the treadmill reports now
float controlMaxSpeed();  // effective: settings, capped by the treadmill's own range
int controlMaxIncline();
float controlTargetSpeed();  // the speed the bridge last asked for
int controlTargetIncline();   // the incline the bridge last asked for
// What the belt is set to now: the bridge's target, or your own value when you changed it on the treadmill (or the
// bridge did not start the belt). Change only speed or only incline? Send this for the other one.
void controlCurrent(float& speedKmh, int& incline);
// pause = FitShow 53 0A / FTMS 08 02: the belt stops, the workout can be resumed. Always allowed.
void controlStop(bool pause, const char* reason);
// The pause at the end of a program: resumes at this speed without incline, and becomes a stop after PROGRAM_PAUSE_MIN.
void controlPauseAfterProgram(float resumeKmh);
// True once after a STOP during a pause (yours, or because it took too long): the workout is over (stats.cpp).
bool controlPauseEnded();

void controlJson(String& j);  // state for /api/status, added to j

// Short state for MQTT / Home Assistant
// From PAUSE until the belt runs again after RESUME (the workout continues; the treadmill may reset its counters).
bool controlInPause();
enum class Phase : uint8_t { Idle, Starting, Running, Stopping, Paused };
Phase controlPhaseNow();
const char* phaseName(Phase p);  // idle, starting, running, stopping, paused (API, MQTT and log text)
const char* controlPhase();      // phaseName(controlPhaseNow())
inline bool controlIdle() { return controlPhaseNow() == Phase::Idle; }  // the bridge does not control the belt
bool controlArmed();
uint32_t controlArmedLeftS();
const String& controlLastEvent();
