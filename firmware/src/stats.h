#pragma once
#include <Arduino.h>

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
void statsSet(double distanceKm, double kcal, uint32_t hours);  // e.g. take over the console's odometer
String statsJson();

// Workout history (last 50, newest first), needs the clock (NTP) for dates.
String statsHistoryJson();
String statsHistoryCsv();
bool statsClockValid();
String statsIsoTime(uint32_t epoch);  // "" if 0
