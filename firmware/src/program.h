#pragma once
#include <Arduino.h>

// Workout programs run by the bridge (see lib/Workout): stored in flash (LittleFS /p), started from the web page.
// Every speed / incline change goes through control.cpp, so the limits, STOP-always and the optional auto-stop
// (heartbeat from the page or Home Assistant) apply as with manual control. A program never starts the belt by
// itself: only "Start" (the same arming rule as the normal Start) does. At the end the belt pauses, stops, or runs
// on at a chosen speed (setting prog_end).

void programSetup();  // after statsSetup (LittleFS)
void programLoop();

bool programActive();
String programStateText();  // short, for Home Assistant: "Intervals 3/12 · 8.5 km/h · 1:20 left", "" when none
void programJson(String& j);  // state for /api/status, added to j
// A speed/incline target from someone else (page, Home Assistant, app) while a program runs: with the setting
// "Your changes hold" it is kept until the next step. Called by control.cpp.
void programUserTarget(float speedKmh, int incline, bool speedChanged, bool inclineChanged);
