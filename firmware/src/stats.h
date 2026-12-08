#pragma once
#include <Arduino.h>
#include <functional>

// Long-term counters, kept by the bridge in flash (NVS namespace "stats"), so they survive restarts and updates.
// They count EVERY workout the treadmill reports: started from the bridge, Home Assistant, the FitShow app or the
// console. Deltas come from the treadmill's own workout counters (distance, time, kcal, steps), which reset to 0
// after each workout. Day/week/month totals are left to Home Assistant (statistics / utility meters).
struct Totals {
  double distanceM = 0;
  double kcal = 0;
  uint32_t timeS = 0;
  uint32_t steps = 0;
  uint32_t workouts = 0;
};
struct Workout {  // last finished workout
  uint32_t distanceM = 0, timeS = 0, kcal = 0, steps = 0;
  float avgKmh = 0, maxKmh = 0;
  uint32_t endedUptimeS = 0;  // bridge uptime when it ended (no clock)
  bool valid = false;
};

void statsSetup();
void statsLoop();
const Totals& statsTotals();
const Workout& statsLastWorkout();
bool statsWorkoutActive();
void statsReset();                                              // all totals to 0
void statsSet(double distanceKm, double kcal, double hours);  // e.g. take over the console odometer; negative = keep
String statsJson();

// Workout history (last 50, newest first), needs the clock (NTP) for dates.
String statsHistoryJson();
String statsHistoryCsv();
bool statsClockValid();
String statsIsoTime(uint32_t epoch);  // "" if 0

// ---- Maintenance reminder (e.g. lubricate the belt), interval from cfg.maintKm / cfg.maintDays ----
bool statsMaintEnabled();
bool statsMaintDue();
float statsMaintKmLeft();   // negative = overdue; only meaningful when cfg.maintKm > 0
int statsMaintDaysLeft();   // negative = overdue; INT32_MIN when unknown (no clock / days off)
void statsMaintDone();      // "done now": starts a new interval
String statsMaintJson();

// ---- Workout tracks (samples every few seconds), kept in flash for the last workouts, exported as TCX ----
// Emits the TCX file of the workout that started at epoch `start` in pieces. False if there is no track.
bool statsTcx(uint32_t start, const std::function<void(const String&)>& out);

// ---- Backup ----
String statsBackupJson();                 // totals + maintenance state
bool statsRestoreJson(const String& j);   // from statsBackupJson()
