#include "mqtt.h"

#include <PubSubClient.h>
#include <WiFi.h>
#include <esp_system.h>
#include <climits>

#include "config.h"
#include "control.h"
#include "fitshow.h"
#include "ftms.h"
#include "json.h"
#include "health.h"
#include "log.h"
#include "relay.h"
#include "program.h"
#include "settings.h"
#include "stats.h"
#include "hr.h"
#include "pod.h"
#include "treadmill.h"
#include "fwupdate.h"

namespace {

const char* kAvail = "treadmill_bridge/availability";
const char* kState = "treadmill_bridge/state";
const char* kCmd = "treadmill_bridge/cmd/";    // + name
const char* kHaStatus = "homeassistant/status";
const char* kUpdate = "treadmill_bridge/update";  // state of the firmware update entity

WiFiClient gNet;
PubSubClient gMqtt(gNet);
uint32_t gLastAttempt = 0;
bool gPaused = false;  // mqttPause: no broker connection (frees its socket buffers)
uint32_t gLastState = 0;
uint32_t gLastBeat = 0;
bool gHaOnline = true;
int gNext = 0;                // discovery: the next entity to announce; kDone = all sent
constexpr int kDone = 999;
uint32_t gConnectedAt = 0;
bool gStartedByHa = false;   // only then does MQTT keep the control heartbeat alive
float gWantSpeed = 0;  // set from cfg.startSpeed in mqttSetup
int gWantIncline = 0;
uint32_t gConnects = 0;
uint16_t gUnreachable = 0;  // connects in a row that found no broker on the network (not a refused login)

// Optional values: announced to HA only once a treadmill has actually sent them (other models may have them).
enum Extra : uint16_t {
  X_AVG_SPEED = 1 << 0, X_ELEVATION = 1 << 1, X_KCAL_H = 1 << 2, X_MET = 1 << 3, X_REMAINING = 1 << 4,
  X_POWER = 1 << 5, X_MACHINE = 1 << 6, X_TRAINING = 1 << 7, X_FORCE = 1 << 8, X_KCAL_MIN = 1 << 9, X_CADENCE = 1 << 10,
};
uint16_t gExtras = 0;     // seen since boot
uint16_t gAnnounced = 0;  // of those: announced in discovery
struct ExtraVals {
  float avgSpeed = 0, elevUp = 0, met = 0;
  int kcalH = 0, kcalMin = 0, remaining = 0, power = 0, force = 0;
  String machine, training;
  int cadence = 0;
} gX;
uint8_t gLastCode = 0;
bool gHaveCode = false;

const char* uid() {
  static char b[13];
  if (!b[0]) {
    uint64_t mac = ESP.getEfuseMac();
    snprintf(b, sizeof(b), "%04x%08x", (uint16_t)(mac >> 32), (uint32_t)mac);
  }
  return b;
}

// Straight from the text to the network: PubSubClient's own buffer stays small (it only has to hold commands).
bool publish(const char* topic, const String& text, bool retained) {
  return gMqtt.beginPublish(topic, text.length(), retained) &&
         gMqtt.write((const uint8_t*)text.c_str(), text.length()) == text.length() && gMqtt.endPublish();
}

void publishUpdate() {
  String j;
  put(j, "{\"installed_version\":\"" FW_VERSION "\",\"latest_version\":\"%\",\"title\":\"Treadmill Bridge firmware\",\"in_progress\":%",
      {updateLatest().length() ? updateLatest().c_str() : FW_VERSION, updateBusy()});
  if (updateReleaseUrl().length()) put(j, ",\"release_url\":\"%\"", {updateReleaseUrl()});
  put(j, "}");
  publish(kUpdate, j, true);
}

// ---- Home Assistant discovery: one retained message per entity under homeassistant/<component>/... ----

enum Comp : uint8_t { SENSOR, BINARY, SWITCH, NUMBER, BUTTON, UPDATE };
const char* const kComp[] = {"sensor", "binary_sensor", "switch", "number", "button", "update"};
enum When : uint8_t {
  ALWAYS,
  SEEN,       // only once the treadmill has sent that value (gExtras)
  ARMING,     // only while arming is required
  MOTOR_INC,  // only when manual incline is off (motorized incline)
  MAINT, MAINT_KM, MAINT_DAYS,  // only while a maintenance interval is set
};
struct Entity {
  Comp comp;
  When when;
  uint16_t extra;     // SEEN: which value
  const char* id;
  const char* name;
  const char* key;    // its value in the state message (nullptr: none)
  const char* unit;
  const char* cls;    // device class
  const char* state;  // state class
  const char* icon;
  const char* cmd;    // command topic
  const char* cat;    // entity category
};
#define MEAS "measurement"
#define TOTAL "total_increasing"
#define DIAG "diagnostic"
const Entity kEntities[] = {
    {SENSOR, ALWAYS, 0, "speed", "Speed", "speed", "km/h", "speed", MEAS, nullptr, nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "incline", "Incline", "incline", "%", nullptr, MEAS, "slope-uphill", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "distance", "Distance", "distance", "m", "distance", TOTAL, nullptr, nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "elapsed", "Workout time", "elapsed", "s", "duration", MEAS, nullptr, nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "kcal", "Calories", "kcal", "kcal", nullptr, TOTAL, "fire", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "heart_rate", "Heart rate", "hr", "bpm", nullptr, MEAS, "heart-pulse", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "steps", "Steps", "steps", "steps", nullptr, TOTAL, "shoe-print", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "treadmill_state", "Treadmill state", "fs_state", nullptr, nullptr, nullptr, "run", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "control_phase", "Control phase", "phase", nullptr, nullptr, nullptr, "state-machine", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "program", "Program", "program", nullptr, nullptr, nullptr, "format-list-numbered", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "last_event", "Last control event", "event", nullptr, nullptr, nullptr, "message-text", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "rssi", "Wi-Fi signal", "rssi", "dBm", "signal_strength", MEAS, nullptr, nullptr, DIAG},
    // health
    {SENSOR, ALWAYS, 0, "ip", "IP address", "ip", nullptr, nullptr, nullptr, "ip-network", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "uptime", "Uptime", "uptime", "s", "duration", nullptr, "timer-outline", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "free_memory", "Free memory", "heap", "kB", "data_size", MEAS, "memory", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "firmware", "Firmware", "fw", nullptr, nullptr, nullptr, "chip", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "restart_reason", "Last restart reason", "reset", nullptr, nullptr, nullptr, "restart-alert", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "mqtt_connects", "MQTT connects since boot", "mqtt_connects", nullptr, nullptr, nullptr, "lan-connect", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "wifi_ssid", "Wi-Fi network", "ssid", nullptr, nullptr, nullptr, "wifi", nullptr, DIAG},
    {BUTTON, ALWAYS, 0, "restart", "Restart bridge", nullptr, nullptr, "restart", nullptr, nullptr, "restart", DIAG},
    // long-term counters (total_increasing: HA makes day/week/month statistics from these)
    {SENSOR, ALWAYS, 0, "total_distance", "Total distance", "tot_km", "km", "distance", TOTAL, "counter", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "total_calories", "Total calories", "tot_kcal", "kcal", nullptr, TOTAL, "fire-circle", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "total_time", "Total time", "tot_h", "h", "duration", TOTAL, "timer", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "total_steps", "Total steps", "tot_steps", "steps", nullptr, TOTAL, "shoe-print", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "workouts", "Workouts", "workouts", nullptr, nullptr, TOTAL, "counter", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "last_workout_distance", "Last workout distance", "last_km", "km", "distance", nullptr, "map-marker-distance", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "last_workout_time", "Last workout time", "last_min", "min", "duration", nullptr, "timer-check", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "last_workout_calories", "Last workout calories", "last_kcal", "kcal", nullptr, nullptr, "fire", nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "last_workout_avg_speed", "Last workout average speed", "last_avg", "km/h", "speed", nullptr, nullptr, nullptr, nullptr},
    {BINARY, ALWAYS, 0, "problem", "Problem", "problem", nullptr, "problem", nullptr, nullptr, nullptr, nullptr},
    {SENSOR, ALWAYS, 0, "fault_code", "Fault code", "fault_code", nullptr, nullptr, nullptr, "alert-circle-outline", nullptr, DIAG},
    {SENSOR, ALWAYS, 0, "pace", "Pace", "pace", nullptr, nullptr, nullptr, "timer-sand", nullptr, nullptr},
    // optional values
    {SENSOR, SEEN, X_AVG_SPEED, "avg_speed", "Average speed", "avg_speed", "km/h", "speed", MEAS, nullptr, nullptr, nullptr},
    {SENSOR, SEEN, X_ELEVATION, "elevation_gain", "Elevation gain", "elevation", "m", "distance", TOTAL, "elevation-rise", nullptr, nullptr},
    {SENSOR, SEEN, X_KCAL_H, "kcal_per_hour", "Calories per hour", "kcal_h", "kcal/h", nullptr, MEAS, "fire", nullptr, nullptr},
    {SENSOR, SEEN, X_KCAL_MIN, "kcal_per_minute", "Calories per minute", "kcal_min", "kcal/min", nullptr, MEAS, "fire", nullptr, nullptr},
    {SENSOR, SEEN, X_MET, "met", "MET", "met", nullptr, nullptr, MEAS, "run-fast", nullptr, nullptr},
    {SENSOR, SEEN, X_REMAINING, "remaining_time", "Remaining time", "remaining", "s", "duration", nullptr, "timer-sand-complete", nullptr, nullptr},
    {SENSOR, SEEN, X_POWER, "power", "Power", "power", "W", "power", MEAS, nullptr, nullptr, nullptr},
    {SENSOR, SEEN, X_CADENCE, "cadence", "Cadence", "cadence", "spm", nullptr, MEAS, "shoe-print", nullptr, nullptr},
    {SENSOR, SEEN, X_FORCE, "force", "Force on belt", "force", "N", nullptr, MEAS, "weight", nullptr, nullptr},
    {SENSOR, SEEN, X_MACHINE, "machine_status", "Machine status", "machine", nullptr, nullptr, nullptr, "information-outline", nullptr, DIAG},
    {SENSOR, SEEN, X_TRAINING, "training_status", "Training status", "training", nullptr, nullptr, nullptr, "clipboard-pulse-outline", nullptr, nullptr},
    {BINARY, ALWAYS, 0, "connected", "Treadmill connected", "connected", nullptr, "connectivity", nullptr, nullptr, nullptr, nullptr},
    {BINARY, ALWAYS, 0, "app_connected", "App connected", "app", nullptr, nullptr, nullptr, "cellphone-link", nullptr, nullptr},
    {BINARY, ALWAYS, 0, "running", "Belt running", "running", nullptr, "running", nullptr, nullptr, nullptr, nullptr},
    // controls (all through control.cpp)
    {SWITCH, ARMING, 0, "armed", "Control armed", "armed", nullptr, nullptr, nullptr, "shield-key", "arm", nullptr},
    {SENSOR, ARMING, 0, "arm_left", "Control armed time left", "armed_left", "s", "duration", nullptr, nullptr, nullptr, DIAG},
    {SWITCH, ALWAYS, 0, "require_arm", "Arming required", "require_arm", nullptr, nullptr, nullptr, "shield-lock-outline", "require_arm", "config"},
    {NUMBER, ALWAYS, 0, "target_speed", "Target speed", "target_speed", "km/h", nullptr, nullptr, "speedometer", "speed", nullptr},
    {NUMBER, MOTOR_INC, 0, "target_incline", "Target incline", "target_incline", nullptr, nullptr, nullptr, "slope-uphill", "incline", nullptr},
    {BUTTON, ALWAYS, 0, "start", "Start", nullptr, nullptr, nullptr, nullptr, "play", "start", nullptr},
    {BUTTON, ALWAYS, 0, "stop", "Stop", nullptr, nullptr, nullptr, nullptr, "stop", "stop", nullptr},
    {BUTTON, ALWAYS, 0, "pause", "Pause", nullptr, nullptr, nullptr, nullptr, "pause", "pause", nullptr},
    {BUTTON, ALWAYS, 0, "resume", "Resume", nullptr, nullptr, nullptr, nullptr, "play-pause", "resume", nullptr},
    // maintenance reminder
    {SENSOR, MAINT_KM, 0, "maintenance_km_left", "Maintenance in", "maint_km", "km", "distance", nullptr, "oil", nullptr, nullptr},
    {SENSOR, MAINT_DAYS, 0, "maintenance_days_left", "Maintenance in days", "maint_days", "d", "duration", nullptr, "calendar-clock", nullptr, nullptr},
    {BINARY, MAINT, 0, "maintenance_due", "Maintenance due", "maint_due", nullptr, "problem", nullptr, "oil", nullptr, nullptr},
    {BUTTON, MAINT, 0, "maintenance_done", "Maintenance done", nullptr, nullptr, nullptr, nullptr, "check-circle-outline", "maint_done", nullptr},
    // firmware update (GitHub releases): install from HA
    {UPDATE, ALWAYS, 0, "firmware_update", "Firmware", nullptr, nullptr, "firmware", nullptr, nullptr, "update", "config"},
};
#undef MEAS
#undef TOTAL
#undef DIAG
constexpr int kNEntities = sizeof(kEntities) / sizeof(kEntities[0]);

bool wanted(const Entity& e) {
  switch (e.when) {
    case SEEN: return gAnnounced & e.extra;
    case ARMING: return cfg.requireArm;
    case MOTOR_INC: return !cfg.fixedIncline();
    case MAINT: return statsMaintEnabled();
    case MAINT_KM: return cfg.maintKm > 0;
    case MAINT_DAYS: return cfg.maintDays > 0;
    default: return true;
  }
}

String entityConfig(const Entity& e) {
  String p;
  p.reserve(640);
  put(p, "{\"name\":\"%\",\"uniq_id\":\"treadmill_bridge_%_%\",\"obj_id\":\"treadmill_%\",\"avty_t\":\"%\",\"dev\":{\"ids\":[\"treadmill_bridge_%\"],"
         "\"name\":\"Treadmill Bridge\",\"mf\":\"DIY\",\"mdl\":\"ESP32 FitShow/FTMS bridge\",\"sw\":\"" FW_VERSION "\",\"cu\":\"http://%/\"}",
      {e.name, uid(), e.id, e.id, kAvail, uid(), WiFi.localIP().toString()});
  if (e.key) put(p, ",\"stat_t\":\"%\",\"val_tpl\":\"{{ value_json.% }}\"", {kState, e.key});
  if (e.cmd) put(p, ",\"cmd_t\":\"%%\"", {kCmd, e.cmd});
  if (e.unit) put(p, ",\"unit_of_meas\":\"%\"", {e.unit});
  if (e.cls) put(p, ",\"dev_cla\":\"%\"", {e.cls});
  if (e.state) put(p, ",\"stat_cla\":\"%\"", {e.state});
  if (e.icon) put(p, ",\"ic\":\"mdi:%\"", {e.icon});
  if (e.cat) put(p, ",\"ent_cat\":\"%\"", {e.cat});
  if (e.comp == BINARY) put(p, ",\"pl_on\":\"ON\",\"pl_off\":\"OFF\"");
  if (e.comp == UPDATE) put(p, ",\"stat_t\":\"%\",\"pl_inst\":\"install\"", {kUpdate});
  if (e.comp == NUMBER) {
    if (!strcmp(e.cmd, "speed")) put(p, ",\"min\":1,\"max\":%,\"step\":0.1,\"mode\":\"box\"", {{controlMaxSpeed(), 1}});
    else put(p, ",\"min\":0,\"max\":%,\"step\":1,\"mode\":\"box\"", {controlMaxIncline()});
  }
  put(p, "}");
  return p;
}

// What a discovery round announces: everything, or only what changed (a new optional value, the treadmill's range).
enum Round : uint8_t { R_ALL, R_SEEN, R_NUMBER };
Round gRound = R_ALL;

bool inRound(const Entity& e) {
  return gRound == R_ALL || (gRound == R_SEEN ? e.when == SEEN : e.comp == NUMBER);
}

// A partial round asked for while another round runs: everything again.
void rediscover(Round r = R_ALL) {
  gRound = gNext == kDone || gRound == r ? r : R_ALL;
  gNext = 0;
}

// One entity at a time, so the bridge keeps working meanwhile; about 3 s for all of them. Entities that do not apply
// (any more) get an empty message: Home Assistant removes them.
void discoveryStep() {
  static uint32_t last = 0;
  if (gNext == kDone || millis() - last < 40) return;
  last = millis();
  if (gNext == 0 && gRound != R_NUMBER) gAnnounced = gExtras;
  while (gNext < kNEntities &&
         (!inRound(kEntities[gNext]) || (kEntities[gNext].when == SEEN && !wanted(kEntities[gNext]))))
    gNext++;
  if (gNext < kNEntities) {
    const Entity& e = kEntities[gNext++];
    char topic[96];
    snprintf(topic, sizeof(topic), "homeassistant/%s/treadmill_bridge_%s/%s/config", kComp[e.comp], uid(), e.id);
    if (!publish(topic, wanted(e) ? entityConfig(e) : String(), true)) logf("MQTT: discovery for %s FAILED", e.id);
    return;
  }
  gNext = kDone;
  if (gRound == R_ALL) publishUpdate();
  gLastState = 0;  // the values at once
  logf("MQTT: discovery published%s", gRound == R_SEEN ? " (optional values)" : gRound == R_NUMBER ? " (speed range)" : "");
}

// Optional values: remembered once seen, the last value is published ever after.
void noteExtras(bool haveT, const ftms::TreadmillData& t) {
  if (haveT && t.hasElevation) { gX.elevUp = t.elevGainPosM / 10.0f; gExtras |= X_ELEVATION; }
  else if (statsWorkoutActive() && statsCurrentElevationM() >= 0.1f) { gX.elevUp = statsCurrentElevationM(); gExtras |= X_ELEVATION; }
  else if (!statsWorkoutActive() && (gExtras & X_ELEVATION)) { gX.elevUp = 0; }
  if (haveT) {
    if (t.hasAvgSpeed) { gX.avgSpeed = t.avgSpeedKmh; gExtras |= X_AVG_SPEED; }
    if (t.hasEnergy && t.kcalPerHour != 0xFFFF) { gX.kcalH = t.kcalPerHour; gExtras |= X_KCAL_H; }
    if (t.hasEnergy && t.kcalPerMin != 0xFF) { gX.kcalMin = t.kcalPerMin; gExtras |= X_KCAL_MIN; }
    if (t.hasMet) { gX.met = t.met; gExtras |= X_MET; }
    if (t.hasRemaining) { gX.remaining = t.remainingS; gExtras |= X_REMAINING; }
    if (t.hasForcePower) { gX.power = t.powerW; gX.force = t.forceN; gExtras |= X_POWER | X_FORCE; }
  }
  uint8_t c;
  gX.cadence = podCadence(c) ? c : 0;
  if (podConnected()) gExtras |= X_CADENCE;  // foot sensor
  int pw = estimatedPowerW();
  if (pw >= 0) { gX.power = pw; gExtras |= X_POWER; }  // estimate (setting)
  String mach, train;
  treadmillFtmsStatus(mach, train);
  if (mach.length()) { gX.machine = mach; gExtras |= X_MACHINE; }
  if (train.length()) { gX.training = train; gExtras |= X_TRAINING; }
  if ((gExtras & ~gAnnounced) && gNext == kDone) rediscover(R_SEEN);  // a new value appeared: announce its sensor
}

const char* onOff(bool b) { return b ? "ON" : "OFF"; }

// The target speed and incline in Home Assistant: what the belt is set to while it runs (also when that was changed on
// the page or the treadmill), and after a workout the start speed again: the next start must not begin where the last
// workout ended. What is set while the belt stands still counts for the next start.
void followTargets() {
  static bool moved = false;
  float spd = 0;
  int inc = 0;
  const bool moves = controlReported(spd, inc) && spd > 0;
  if (moves || !controlIdle()) {
    moved = true;
    if (controlPhaseNow() == Phase::Stopping) return;
    controlCurrent(spd, inc);
    gWantSpeed = fmaxf(1.0f, spd);
    gWantIncline = inc;
  } else if (moved) {
    moved = false;
    gWantSpeed = cfg.startSpeed;
    gWantIncline = 0;
  }
}

// One JSON state message with every sensor value (HA picks its value with a template); every 1 s while the belt
// runs or an app is connected, else every 5 s.
void publishState() {
  ftms::TreadmillData t;
  fitshow::Status s;
  uint32_t ageT = 0, ageS = 0;
  bool haveT = treadmillLastFtms(t, ageT) && ageT < 5000;
  bool haveS = treadmillLastStatus(s, ageS) && ageS < 5000;
  bool conn = treadmillConnected();
  // For what the treadmill does not send; and many treadmills begin at 0 again after a pause: the workout goes on.
  const Workout none, *now = statsCurrentWorkout();
  const Workout& cur = now ? *now : none;

  float speed = haveT && t.hasSpeed ? t.speedKmh : (haveS ? s.speedKmh() : 0);
  uint8_t strap = 0;
  String j;
  j.reserve(1400);
  put(j, "{\"connected\":\"%\",\"app\":\"%\",\"running\":\"%\",\"speed\":%,\"incline\":%,\"distance\":%,\"elapsed\":%,\"kcal\":%,\"hr\":%,"
         "\"steps\":%,\"fs_state\":\"%\"",
      {onOff(conn), onOff(relayAppInControl()), onOff(speed > 0), {speed, 2},
       {cfg.fixedIncline() ? cfg.fixedInclinePct() : (haveT && t.hasIncline ? t.inclinePct : (haveS ? (float)s.incline : 0)), 1},
       max<uint32_t>(cur.distanceM, haveT && t.hasDistance ? t.distanceM : haveS ? s.distanceRaw : 0),
       max<uint32_t>(cur.timeS, haveT && t.hasElapsed ? t.elapsedS : haveS ? s.seconds : 0),
       max<uint32_t>(cur.kcal, haveT && t.hasEnergy ? t.kcalTotal : haveS ? s.kcal : 0), hrBpm(strap) ? strap : (haveT && t.hasHeartRate ? t.heartRate : (haveS ? s.heartRate : 0)),
       max<uint32_t>(cur.steps, haveS ? s.steps : 0), !conn ? "disconnected" : haveS ? fitshow::stateName(s.state) : "unknown"});
  const Totals& tot = statsTotals();
  const Workout& lw = statsLastWorkout();
  // (always published, 0 until the first workout, so HA templates never see a missing key)
  put(j, ",\"tot_km\":%,\"tot_kcal\":%,\"tot_h\":%,\"tot_steps\":%,\"workouts\":%,\"last_km\":%,\"last_min\":%,\"last_kcal\":%,\"last_avg\":%",
      {{tot.distanceM / 1000.0, 3}, {tot.kcal, 0}, {tot.timeS / 3600.0, 3}, tot.steps, tot.workouts, {lw.distanceM / 1000.0, 2},
       {lw.timeS / 60.0, 1}, lw.kcal, {lw.avgKmh, 1}});
  bool problem = haveS && (s.state == 5 || s.state == 6);
  if (haveS && s.hasCode && problem) { gLastCode = s.code; gHaveCode = true; }
  char pace[16] = "-";
  if (speed >= 1.0f) {
    const unsigned ps = (unsigned)(3600.0f / speed + 0.5f);  // at most 3600 s per km
    snprintf(pace, sizeof(pace), "%u:%02u", ps / 60, ps % 60);
  }
  put(j, ",\"problem\":\"%\",\"fault_code\":\"%\",\"pace\":\"%\"",
      {onOff(problem), !problem ? Arg("none") : gHaveCode ? Arg(gLastCode) : Arg("unknown"), pace});
  noteExtras(haveT, t);
  if (gExtras & X_AVG_SPEED) put(j, ",\"avg_speed\":%", {{gX.avgSpeed, 2}});
  if (gExtras & X_ELEVATION) put(j, ",\"elevation\":%", {{gX.elevUp, 1}});
  if (gExtras & X_KCAL_H) put(j, ",\"kcal_h\":%", {gX.kcalH});
  if (gExtras & X_KCAL_MIN) put(j, ",\"kcal_min\":%", {gX.kcalMin});
  if (gExtras & X_MET) put(j, ",\"met\":%", {{gX.met, 1}});
  if (gExtras & X_REMAINING) put(j, ",\"remaining\":%", {gX.remaining});
  if (gExtras & X_POWER) put(j, ",\"power\":%", {gX.power});
  if (gExtras & X_FORCE) put(j, ",\"force\":%", {gX.force});
  if (gExtras & X_CADENCE) put(j, ",\"cadence\":%", {gX.cadence});
  if (gExtras & X_MACHINE) put(j, ",\"machine\":\"%\"", {esc(gX.machine)});
  if (gExtras & X_TRAINING) put(j, ",\"training\":\"%\"", {esc(gX.training)});
  String prog = programStateText();
  put(j, ",\"phase\":\"%\",\"armed\":\"%\",\"require_arm\":\"%\",\"armed_left\":%,\"target_speed\":%,\"target_incline\":%,\"event\":\"%\","
         "\"program\":\"%\",\"rssi\":%,\"ip\":\"%\",\"uptime\":%,\"heap\":%,\"fw\":\"" FW_VERSION "\",\"reset\":\"%\",\"mqtt_connects\":%,"
         "\"ssid\":\"%\",\"maint_due\":\"%\"",
      {controlPhase(), onOff(controlArmed()), onOff(cfg.requireArm), controlArmedLeftS(), {gWantSpeed, 1}, gWantIncline,
       esc(controlLastEvent()), prog.length() ? esc(prog) : Arg("none"), WiFi.RSSI(), WiFi.localIP().toString(), millis() / 1000,
       ESP.getFreeHeap() / 1024, healthResetReason(), gConnects, esc(WiFi.SSID()), onOff(statsMaintDue())});
  if (cfg.maintKm > 0) put(j, ",\"maint_km\":%", {{max(0.0f, statsMaintKmLeft()), 1}});
  int md = statsMaintDaysLeft();
  if (cfg.maintDays > 0) put(j, ",\"maint_days\":%", {md == INT32_MIN ? Arg(nullptr) : Arg(max(0, md))});
  put(j, "}");
  publish(kState, j, false);
}

// Commands from Home Assistant (treadmill_bridge/cmd/<name>). Belt commands go through control.cpp only.
void onMessage(char* topic, byte* payload, unsigned int len) {
  String t(topic);
  String v;
  for (unsigned int i = 0; i < len && i < 32; i++) v += (char)payload[i];
  v.trim();

  if (t == kHaStatus) {
    gHaOnline = v == "online";
    // HA restarted: announce again. (Right after connecting the broker sends the stored "online": nothing new.)
    if (gHaOnline && millis() - gConnectedAt > 3000) rediscover();
    return;
  }
  if (!t.startsWith(kCmd)) return;
  String c = t.substring(strlen(kCmd));
  String err;
  logf("MQTT cmd %s %s", c.c_str(), v.c_str());

  if (c == "stop" || c == "pause") {  // always allowed
    if (c == "stop") gStartedByHa = false;  // after a pause HA may resume its own workout
    controlStop(c == "pause", "Home Assistant");
  } else if (c == "require_arm") {
    settingsSetRequireArm(v == "ON");
    rediscover();  // show or remove "Control armed"
  } else if (c == "arm") {
    if (v == "ON") controlArm();
    else { gStartedByHa = false; controlDisarm(); }
  } else if (c == "speed" || c == "incline") {
    if (c == "incline" && cfg.fixedIncline()) return;
    if (c == "speed") gWantSpeed = fminf(fmaxf(1.0f, v.toFloat()), controlMaxSpeed());  // in this order "nan" becomes 1
    else gWantIncline = constrain(v.toInt(), 0, controlMaxIncline());
    const Phase ph = controlPhaseNow();
    float spd = 0;
    int inc = 0;
    if (ph == Phase::Running || ph == Phase::Starting || ph == Phase::Paused) {
      // Change only what HA changed: the other value stays what the belt is set to now (a program step, a change from
      // the page or on the treadmill itself), not HA's own last value.
      controlCurrent(spd, inc);
      if (c == "speed") gWantIncline = inc;
      else gWantSpeed = spd;
      if (!controlSetTarget(gWantSpeed, gWantIncline, err)) logf("MQTT: target refused: %s", err.c_str());
    } else if (ph == Phase::Idle && (relayAppInControl() || (controlReported(spd, inc) && spd > 0))) {
      // Started in an app or on the treadmill itself: change only what HA changed, keep the other value as it is.
      if (controlReported(spd, inc)) {
        if (spd > 0) controlCurrent(spd, inc);
        if (c == "speed") gWantIncline = inc;
        else gWantSpeed = spd >= 1.0f ? spd : gWantSpeed;
      }
      if (!controlSetTarget(gWantSpeed, gWantIncline, err)) logf("MQTT: target refused: %s", err.c_str());
    }
  } else if (c == "restart") {
    if (controlIdle() && !relayAppConnected()) {
      logf("MQTT: restart requested by Home Assistant");
      gMqtt.publish(kAvail, "offline", true);
      delay(300);
      ESP.restart();
    } else {
      logf("MQTT: restart refused: belt controlled or app connected");
    }
  } else if (c == "maint_done") {
    statsMaintDone();
  } else if (c == "update") {
    if (v == "install") {
      if (updateInstall(err)) {
        gMqtt.publish(kAvail, "offline", true);
      } else {
        logf("MQTT: update refused: %s", err.c_str());
      }
    }
  } else if (c == "resume") {
    if (controlResume(err)) gStartedByHa = true;
    else logf("MQTT: resume refused: %s", err.c_str());
  } else if (c == "start") {
    if (controlStart("", gWantSpeed, err)) {
      gStartedByHa = true;
      if (gWantIncline) controlSetTarget(gWantSpeed, gWantIncline, err);  // sent once RUNNING
    } else {
      logf("MQTT: start refused: %s", err.c_str());
    }
  }
  gLastState = 0;  // publish the new state right away
}

// Connects with a last will ("offline" on the availability topic), then subscribes to the commands and HA status.
void connect() {
  String client = String("treadmill-bridge-") + uid();
  bool ok = gMqtt.connect(client.c_str(), cfg.mqttUser.c_str(), cfg.mqttPass.c_str(), kAvail, 1, true, "offline");
  if (!ok) {
    const int st = gMqtt.state();
    logf("MQTT: connect to %s:%d failed (state %d)", cfg.mqttHost.c_str(), cfg.mqttPort, st);
    // -2: no connection to the broker, -4: no answer. A refused login (4, 5) means the network itself works.
    gUnreachable = st == MQTT_CONNECT_FAILED || st == MQTT_CONNECTION_TIMEOUT ? (uint16_t)(gUnreachable + (gUnreachable < 60000)) : 0;
    return;
  }
  gConnects++;
  gUnreachable = 0;
  logf("MQTT: connected to %s:%d", cfg.mqttHost.c_str(), cfg.mqttPort);
  gMqtt.publish(kAvail, "online", true);
  gMqtt.subscribe((String(kCmd) + "#").c_str());
  gMqtt.subscribe(kHaStatus);
  gNet.setNoDelay(true);  // small messages go at once
  gHaOnline = true;
  gConnectedAt = millis();
  rediscover();
}

}  // namespace

uint16_t mqttUnreachableInARow() { return gUnreachable; }

void mqttSetup() {
  gWantSpeed = cfg.startSpeed;
  if (cfg.mqttHost.length() == 0) {
    logf("MQTT: disabled (no host in settings)");
    return;
  }
  gMqtt.setServer(cfg.mqttHost.c_str(), cfg.mqttPort);
  gMqtt.setBufferSize(512);  // connecting and commands; our own messages do not go through it
  gMqtt.setKeepAlive(15);
  gMqtt.setSocketTimeout(3);  // don't block the loop (and the safety checks) for long
  gMqtt.setCallback(onMessage);
}

void mqttLoop() {
  if (cfg.mqttHost.length() == 0) return;
  uint32_t now = millis();
  const Phase ph = controlPhaseNow();
  const bool active = ph == Phase::Running || ph == Phase::Starting;
  if (ph == Phase::Idle) gStartedByHa = false;

  if (WiFi.status() != WL_CONNECTED || gPaused) return;
  if (!gMqtt.connected()) {
    if (now - gLastAttempt > 10000) {
      gLastAttempt = now;
      connect();
    }
    return;
  }
  gMqtt.loop();
  static float announcedMax = -1;  // re-announce when the treadmill's own range becomes known
  if (controlMaxSpeed() != announcedMax) { announcedMax = controlMaxSpeed(); rediscover(R_NUMBER); }
  discoveryStep();

  // Heartbeat for a belt started from HA: only while the broker link AND HA are alive.
  if (gStartedByHa && gHaOnline && active && now - gLastBeat > 2000) {
    gLastBeat = now;
    controlHeartbeat();
  }

  static String lastUpd;  // the firmware update entity changed
  static bool lastBusy = false;
  if (lastUpd != updateLatest() || lastBusy != updateBusy()) {
    lastUpd = updateLatest();
    lastBusy = updateBusy();
    publishUpdate();
  }

  followTargets();
  uint32_t every = active || relayAppConnected() ? 1000 : 5000;
  if (gLastState == 0 || now - gLastState > every) {
    gLastState = now ? now : 1;
    publishState();
  }
}

String mqttStateText() {
  if (cfg.mqttHost.length() == 0) return "disabled";
  if (gPaused) return "paused (upload)";
  String s = gMqtt.connected() ? "connected to " : "NOT connected to ";
  s += cfg.mqttHost + ":" + String(cfg.mqttPort) + " as '" + cfg.mqttUser + "'";
  if (gMqtt.connected()) s += gHaOnline ? ", HA online" : ", HA offline";
  return s;
}

void mqttRediscover() { rediscover(); }

void mqttPause(bool on) {
  if (on == gPaused) return;
  gPaused = on;
  if (on) {
    if (gMqtt.connected()) gMqtt.disconnect();  // clean close: no "offline" will, HA keeps the last values
    logf("MQTT: paused");
  } else {
    gLastAttempt = millis() - 10000;  // reconnect right away
    logf("MQTT: resumed");
  }
}
