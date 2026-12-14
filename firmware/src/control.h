#pragma once
#include <Arduino.h>

// CONTROL: start / set speed / stop the belt, with limits from include/config.h:
//  - control must be "armed" before a START (password), and arming expires (a running belt keeps running)
//  - speed and incline are clamped to the configured maximums (default: the treadmill's own range)
//  - auto-stop on: heartbeat lost, max run time (if set), overspeed
//  - stop is always allowed, even when not armed
// The treadmill's own safety key and console stop button always remain the real safety.

void controlLoop();

void controlArm();
void controlDisarm();    // also stops the belt if the bridge started it
void controlHeartbeat(); // the controlling page/script must call this regularly

// proto: "fitshow", "ftms" or "" (= FitShow if available, else FTMS)
bool controlStart(const String& proto, float speedKmh, String& error);
// Only while paused (by the bridge, or at the console): same arming rule as START; the treadmill keeps its counters.
bool controlResume(String& error);
// Also works during a workout started from the FitShow app (relay connected): then it sends FitShow 53 02 directly.
// fromProgram: a workout program on the bridge (does not count as a heartbeat for the auto-stop).
bool controlSetTarget(float speedKmh, int incline, String& error, bool fromProgram = false);
bool controlReported(float& speedKmh, int& incline);  // what the treadmill reports now
float controlMaxSpeed();  // effective: settings, capped by the treadmill's own range
int controlMaxIncline();
float controlTargetSpeed();  // the speed the bridge last asked for
int controlTargetIncline();   // the incline the bridge last asked for
// pause = FitShow 53 0A / FTMS 08 02: the belt stops, the workout can be resumed. Always allowed.
void controlStop(bool pause, const char* reason);

String controlJson();  // state for /api/status

// Short state for MQTT / Home Assistant
// From PAUSE until the belt runs again after RESUME (the workout continues; the treadmill may reset its counters).
bool controlInPause();
const char* controlPhase();  // idle, starting, running, stopping, paused
bool controlArmed();
uint32_t controlArmedLeftS();
String controlLastEvent();  // state for /api/status
