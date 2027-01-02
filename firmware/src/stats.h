#pragma once
#include <Arduino.h>
#include <functional>

#include "json.h"
#include "tcx.h"

// Long-term counters, kept by the bridge in flash (NVS namespace "stats"), so they survive restarts and updates.
// They count EVERY workout the treadmill reports: started from the bridge, Home Assistant, an app or the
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
const Workout* statsCurrentWorkout();  // the running one, or nullptr
float statsCurrentElevationM();        // cumulative positive climb of the running workout (m)
bool statsWorkoutActive();
void statsReset();                                              // all totals to 0
void statsSet(double distanceKm, double kcal, double hours);  // e.g. take over the console odometer; negative = keep
void statsJson(String& j);  // added to j

// Workout history (last 50, newest first), needs the clock (NTP) for dates.
void statsHistoryJson(TextSink& out);
void statsHistoryCsv(TextSink& out);
bool statsClockValid();
String statsIsoTime(uint32_t epoch);  // "" if 0

// ---- Maintenance reminder (e.g. lubricate the belt), interval from cfg.maintKm / cfg.maintDays ----
bool statsMaintEnabled();
bool statsMaintDue();
float statsMaintKmLeft();   // negative = overdue; only meaningful when cfg.maintKm > 0
int statsMaintDaysLeft();   // negative = overdue; INT32_MIN when unknown (no clock / days off)
void statsMaintDone();      // "done now": starts a new interval
void statsMaintJson(String& j);

// ---- Workout tracks (samples every few seconds), kept in flash for the last workouts, exported as TCX ----
// Emits the TCX file of the workout that started at epoch `start` in pieces. False if there is no track.
bool statsTcx(uint32_t start, TextSink& out);
// The FIT file of the same workout, in pieces.
bool statsFit(uint32_t start, const std::function<void(const uint8_t*, size_t)>& out);
bool statsFitSize(uint32_t start, size_t& size);  // only the length (for Content-Length)
// Duration and average speed of the workout that started at `start` (from the history). False if unknown.
bool statsWorkoutInfo(uint32_t start, uint32_t& timeS, float& avgKmh);
// Totals of that workout (history) plus heart rate (track, when stored). False if unknown.
bool statsWorkoutLap(uint32_t start, bridge::TcxLap& lap);
// The current workout's samples for the graph: [[seconds ago, km/h, incline, heart rate], …], oldest first.
void statsTrackJson(TextSink& out);
// A finished workout for its chart: totals + samples [[s, km/h, incline, hr, m], …]. False if there is no such workout.
bool statsWorkoutJson(uint32_t start, TextSink& out);
// Removes a workout from the history and its stored track. The totals stay as they are (Home Assistant counts
// them as ever-increasing: lowering them would count everything again); adjust them on the Stats tab if wanted.
bool statsDeleteWorkout(uint32_t start);

// ---- Backup ----
void statsBackupJson(String& j);          // totals + maintenance state
bool statsRestoreJson(const String& j);   // from statsBackupJson()
