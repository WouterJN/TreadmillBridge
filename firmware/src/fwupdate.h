#pragma once
#include <Arduino.h>

// Firmware updates from GitHub releases (UPDATE_REPO in config.h).
// HTTPS needs ~50 kB of memory, more than is free while Bluetooth runs. So a check or an install restarts the
// bridge into a short "update mode" (Wi-Fi only, no Bluetooth), does the job and restarts normally (~30 s).
// - Check: on request, or weekly at night (Sunday ~03:30, setting "update_check"), only while idle.
//   A bridge that is off at that time makes up for it later (update_due.h).
// - Install: only on request (web page or Home Assistant), only while the belt is idle, no app is connected and no
//   workout is running. Downloads treadmill-bridge-ota.bin over HTTPS (certificates checked) and restarts.
void updateSetup();         // after settingsLoad()
bool updateModePending();   // a job waits: run updateModeRun() instead of the normal start
void updateModeRun();       // does the job, then restarts (never returns)
void updateLoop();
bool updateCheckNow(String& error);  // restarts into update mode
bool updateInstall(String& error);   // restarts into update mode
bool updateAvailable();
const String& updateLatest();      // "" until checked
const String& updateReleaseUrl();
bool updateIdleEnough(String& error);  // no workout, no app, belt not controlled: fit for an update
bool updateBusy();          // restart into update mode pending
void updateJson(String& j);  // added to j
