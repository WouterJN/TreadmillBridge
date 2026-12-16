#pragma once
#include <Arduino.h>

// Workout programs run by the bridge (see lib/Workout): stored in flash (LittleFS /p), started from the web page.
// Every speed / incline change goes through control.cpp, so the limits, STOP-always and the optional auto-stop
// (heartbeat from the page or Home Assistant) apply as with manual control. A program never starts the belt by
// itself: only "Start" (the same arming rule as the normal Start) does. At the end the belt stops, or runs on at a
// chosen speed (setting prog_stop off).

void programSetup();  // after statsSetup (LittleFS)
void programLoop();
class WebServer;
// Adds /api/programs, /api/program... to the web server. auth() sends the login request and returns false if needed.
void programRegisterApi(WebServer& server, bool (*auth)());

bool programActive();
String programStateText();  // short, for Home Assistant: "Intervals 3/12 · 8.5 km/h · 1:20 left", "" when none
String programJson();       // state for /api/status
// A speed/incline target from someone else (page, Home Assistant, app) while a program runs: with the setting
// "Your changes hold" it is kept until the next step. Called by control.cpp.
void programUserTarget(float speedKmh, int incline, bool speedChanged, bool inclineChanged);
