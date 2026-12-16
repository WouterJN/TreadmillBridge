#include "mqtt.h"

#include <PubSubClient.h>
#include <WiFi.h>
#include <esp_system.h>
#include <climits>

#include "config.h"
#include "control.h"
#include "fitshow.h"
#include "ftms.h"
#include "log.h"
#include "relay.h"
#include "program.h"
#include "settings.h"
#include "stats.h"
#include "hr.h"
#include "pod.h"
#include "treadmill.h"
#include "update.h"

namespace {

const char* kBase = "treadmill_bridge";        // topic prefix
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
bool gDiscoverySent = false;
bool gStartedByHa = false;   // only then does MQTT keep the control heartbeat alive
float gWantSpeed = 0;  // set from cfg.startSpeed in mqttSetup
int gWantIncline = 0;
uint32_t gConnects = 0;

// Optional values: announced to HA only once a treadmill has actually sent them (other models may have them).
enum Extra : uint16_t {
  X_AVG_SPEED = 1 << 0, X_ELEVATION = 1 << 1, X_KCAL_H = 1 << 2, X_MET = 1 << 3, X_REMAINING = 1 << 4,
  X_POWER = 1 << 5, X_MACHINE = 1 << 6, X_TRAINING = 1 << 7, X_FORCE = 1 << 8, X_KCAL_MIN = 1 << 9, X_CADENCE = 1 << 10,
};
uint16_t gExtras = 0;     // seen since boot
uint16_t gAnnounced = 0;  // announced in discovery
struct ExtraVals {
  float avgSpeed = 0, elevUp = 0, met = 0;
  int kcalH = 0, kcalMin = 0, remaining = 0, power = 0, force = 0;
  String machine, training;
  int cadence = 0;
} gX;
uint8_t gLastCode = 0;
bool gHaveCode = false;

String uid() {
  uint64_t mac = ESP.getEfuseMac();
  char b[13];
  snprintf(b, sizeof(b), "%04x%08x", (uint16_t)(mac >> 32), (uint32_t)mac);
  return String(b);
}

String deviceJson() {
  return String("{\"ids\":[\"treadmill_bridge_") + uid() +
         "\"],\"name\":\"Treadmill Bridge\",\"mf\":\"DIY\",\"mdl\":\"ESP32 FitShow/FTMS bridge\",\"sw\":\"" FW_VERSION
         "\",\"cu\":\"http://" + WiFi.localIP().toString() + "/\"}";
}

// One discovery message. extra = additional JSON members (without leading comma).
void announce(const char* component, const char* id, const char* name, const String& extra) {
  String topic = String("homeassistant/") + component + "/treadmill_bridge_" + uid() + "/" + id + "/config";
  String p = "{\"name\":\"" + String(name) + "\",\"uniq_id\":\"treadmill_bridge_" + uid() + "_" + id +
             "\",\"obj_id\":\"treadmill_" + id + "\",\"avty_t\":\"" + kAvail + "\",\"dev\":" + deviceJson();
  if (extra.length()) p += "," + extra;
  p += "}";
  if (!gMqtt.publish(topic.c_str(), p.c_str(), true)) logf("MQTT: discovery for %s FAILED (%u bytes)", id, p.length());
}

String sensor(const char* key, const char* unit, const char* devClass, const char* stateClass, const char* icon) {
  String e = String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json." + key + " }}\"";
  if (unit) e += String(",\"unit_of_meas\":\"") + unit + "\"";
  if (devClass) e += String(",\"dev_cla\":\"") + devClass + "\"";
  if (stateClass) e += String(",\"stat_cla\":\"") + stateClass + "\"";
  if (icon) e += String(",\"ic\":\"") + icon + "\"";
  return e;
}

String cmd(const char* name) { return String(kCmd) + name; }

void publishUpdate() {
  String latest = updateLatest();
  String j = "{\"installed_version\":\"" FW_VERSION "\",\"latest_version\":\"" + (latest.length() ? latest : String(FW_VERSION)) +
             "\",\"title\":\"Treadmill Bridge firmware\",\"in_progress\":" + (updateBusy() ? "true" : "false");
  String url = updateReleaseUrl();
  if (url.length()) j += ",\"release_url\":\"" + url + "\"";
  j += "}";
  gMqtt.publish(kUpdate, j.c_str(), true);
}

// An empty retained config removes the entity from Home Assistant.
void removeEntity(const char* component, const char* id) {
  gMqtt.publish((String("homeassistant/") + component + "/treadmill_bridge_" + uid() + "/" + id + "/config").c_str(), "", true);
}

// Home Assistant discovery: one retained config message per entity under homeassistant/<component>/... Optional
// entities (gExtras) only once the treadmill has sent that value; entities no longer wanted get an empty config.
void sendDiscovery() {
  // sensors
  announce("sensor", "speed", "Speed", sensor("speed", "km/h", "speed", "measurement", nullptr));
  announce("sensor", "incline", "Incline", sensor("incline", "%", nullptr, "measurement", "mdi:slope-uphill"));
  announce("sensor", "distance", "Distance", sensor("distance", "m", "distance", "total_increasing", nullptr));
  announce("sensor", "elapsed", "Workout time", sensor("elapsed", "s", "duration", "measurement", nullptr));
  announce("sensor", "kcal", "Calories", sensor("kcal", "kcal", nullptr, "total_increasing", "mdi:fire"));
  announce("sensor", "heart_rate", "Heart rate", sensor("hr", "bpm", nullptr, "measurement", "mdi:heart-pulse"));
  announce("sensor", "steps", "Steps", sensor("steps", "steps", nullptr, "total_increasing", "mdi:shoe-print"));
  announce("sensor", "treadmill_state", "Treadmill state", sensor("fs_state", nullptr, nullptr, nullptr, "mdi:run"));
  announce("sensor", "control_phase", "Control phase", sensor("phase", nullptr, nullptr, nullptr, "mdi:state-machine"));
  announce("sensor", "program", "Program", sensor("program", nullptr, nullptr, nullptr, "mdi:format-list-numbered"));
  announce("sensor", "last_event", "Last control event",
           sensor("event", nullptr, nullptr, nullptr, "mdi:message-text") + ",\"ent_cat\":\"diagnostic\"");
  announce("sensor", "rssi", "Wi-Fi signal",
           sensor("rssi", "dBm", "signal_strength", "measurement", nullptr) + ",\"ent_cat\":\"diagnostic\"");

  // health (diagnostic)
  String diag = ",\"ent_cat\":\"diagnostic\"";
  announce("sensor", "ip", "IP address", sensor("ip", nullptr, nullptr, nullptr, "mdi:ip-network") + diag);
  announce("sensor", "uptime", "Uptime", sensor("uptime", "s", "duration", nullptr, "mdi:timer-outline") + diag);
  announce("sensor", "free_memory", "Free memory", sensor("heap", "kB", "data_size", "measurement", "mdi:memory") + diag);
  announce("sensor", "firmware", "Firmware", sensor("fw", nullptr, nullptr, nullptr, "mdi:chip") + diag);
  announce("sensor", "restart_reason", "Last restart reason",
           sensor("reset", nullptr, nullptr, nullptr, "mdi:restart-alert") + diag);
  announce("sensor", "mqtt_connects", "MQTT connects since boot",
           sensor("mqtt_connects", nullptr, nullptr, nullptr, "mdi:lan-connect") + diag);
  announce("sensor", "wifi_ssid", "Wi-Fi network", sensor("ssid", nullptr, nullptr, nullptr, "mdi:wifi") + diag);
  announce("button", "restart", "Restart bridge",
           String("\"cmd_t\":\"") + cmd("restart") + "\",\"dev_cla\":\"restart\"" + diag);

  // long-term counters (total_increasing: HA makes day/week/month statistics from these)
  announce("sensor", "total_distance", "Total distance", sensor("tot_km", "km", "distance", "total_increasing", "mdi:counter"));
  announce("sensor", "total_calories", "Total calories", sensor("tot_kcal", "kcal", nullptr, "total_increasing", "mdi:fire-circle"));
  announce("sensor", "total_time", "Total time", sensor("tot_h", "h", "duration", "total_increasing", "mdi:timer"));
  announce("sensor", "total_steps", "Total steps", sensor("tot_steps", "steps", nullptr, "total_increasing", "mdi:shoe-print"));
  announce("sensor", "workouts", "Workouts", sensor("workouts", nullptr, nullptr, "total_increasing", "mdi:counter"));
  announce("sensor", "last_workout_distance", "Last workout distance", sensor("last_km", "km", "distance", nullptr, "mdi:map-marker-distance"));
  announce("sensor", "last_workout_time", "Last workout time", sensor("last_min", "min", "duration", nullptr, "mdi:timer-check"));
  announce("sensor", "last_workout_calories", "Last workout calories", sensor("last_kcal", "kcal", nullptr, nullptr, "mdi:fire"));
  announce("sensor", "last_workout_avg_speed", "Last workout average speed", sensor("last_avg", "km/h", "speed", nullptr, nullptr));

  // always: problem + fault code + pace
  announce("binary_sensor", "problem", "Problem",
           String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.problem }}\",\"dev_cla\":\"problem\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\"");
  announce("sensor", "fault_code", "Fault code", sensor("fault_code", nullptr, nullptr, nullptr, "mdi:alert-circle-outline") + diag);
  announce("sensor", "pace", "Pace", sensor("pace", nullptr, nullptr, nullptr, "mdi:timer-sand"));

  // optional, only once seen
  if (gExtras & X_AVG_SPEED) announce("sensor", "avg_speed", "Average speed", sensor("avg_speed", "km/h", "speed", "measurement", nullptr));
  if (gExtras & X_ELEVATION) announce("sensor", "elevation_gain", "Elevation gain", sensor("elevation", "m", "distance", "total_increasing", "mdi:elevation-rise"));
  if (gExtras & X_KCAL_H) announce("sensor", "kcal_per_hour", "Calories per hour", sensor("kcal_h", "kcal/h", nullptr, "measurement", "mdi:fire"));
  if (gExtras & X_KCAL_MIN) announce("sensor", "kcal_per_minute", "Calories per minute", sensor("kcal_min", "kcal/min", nullptr, "measurement", "mdi:fire"));
  if (gExtras & X_MET) announce("sensor", "met", "MET", sensor("met", nullptr, nullptr, "measurement", "mdi:run-fast"));
  if (gExtras & X_REMAINING) announce("sensor", "remaining_time", "Remaining time", sensor("remaining", "s", "duration", nullptr, "mdi:timer-sand-complete"));
  if (gExtras & X_POWER) announce("sensor", "power", "Power", sensor("power", "W", "power", "measurement", nullptr));
  if (gExtras & X_CADENCE) announce("sensor", "cadence", "Cadence", sensor("cadence", "spm", nullptr, "measurement", "mdi:shoe-print"));
  if (gExtras & X_FORCE) announce("sensor", "force", "Force on belt", sensor("force", "N", nullptr, "measurement", "mdi:weight"));
  if (gExtras & X_MACHINE) announce("sensor", "machine_status", "Machine status", sensor("machine", nullptr, nullptr, nullptr, "mdi:information-outline") + diag);
  if (gExtras & X_TRAINING) announce("sensor", "training_status", "Training status", sensor("training", nullptr, nullptr, nullptr, "mdi:clipboard-pulse-outline"));
  gAnnounced = gExtras;

  // binary sensors
  String on = ",\"pl_on\":\"ON\",\"pl_off\":\"OFF\"";
  announce("binary_sensor", "connected", "Treadmill connected",
           String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.connected }}\",\"dev_cla\":\"connectivity\"" + on);
  announce("binary_sensor", "app_connected", "App connected",
           String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.app }}\",\"ic\":\"mdi:cellphone-link\"" + on);
  announce("binary_sensor", "running", "Belt running",
           String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.running }}\",\"dev_cla\":\"running\"" + on);

  // controls (all through control.cpp)
  // "Control armed" and its time left only exist while arming is required (otherwise they are removed)
  if (cfg.requireArm) {
    announce("switch", "armed", "Control armed",
             String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.armed }}\",\"cmd_t\":\"" + cmd("arm") +
                 "\",\"ic\":\"mdi:shield-key\"");
    announce("sensor", "arm_left", "Control armed time left",
             sensor("armed_left", "s", "duration", nullptr, nullptr) + ",\"ent_cat\":\"diagnostic\"");
  } else {
    removeEntity("switch", "armed");
    removeEntity("sensor", "arm_left");
  }
  announce("switch", "require_arm", "Arming required",
           String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.require_arm }}\",\"cmd_t\":\"" +
               cmd("require_arm") + "\",\"ic\":\"mdi:shield-lock-outline\",\"ent_cat\":\"config\"");
  announce("number", "target_speed", "Target speed",
           String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.target_speed }}\",\"cmd_t\":\"" +
               cmd("speed") + "\",\"min\":1,\"max\":" + String(controlMaxSpeed(), 1) +
               ",\"step\":0.1,\"unit_of_meas\":\"km/h\",\"mode\":\"box\",\"ic\":\"mdi:speedometer\"");
  announce("number", "target_incline", "Target incline",
           String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.target_incline }}\",\"cmd_t\":\"" +
               cmd("incline") + "\",\"min\":0,\"max\":" + String(controlMaxIncline()) +
               ",\"step\":1,\"mode\":\"box\",\"ic\":\"mdi:slope-uphill\"");
  announce("button", "start", "Start", String("\"cmd_t\":\"") + cmd("start") + "\",\"ic\":\"mdi:play\"");
  announce("button", "stop", "Stop", String("\"cmd_t\":\"") + cmd("stop") + "\",\"ic\":\"mdi:stop\"");
  announce("button", "pause", "Pause", String("\"cmd_t\":\"") + cmd("pause") + "\",\"ic\":\"mdi:pause\"");
  announce("button", "resume", "Resume", String("\"cmd_t\":\"") + cmd("resume") + "\",\"ic\":\"mdi:play-pause\"");
  // maintenance reminder: only while an interval is set (otherwise the entities are removed)
  struct { const char* comp; const char* id; } maint[] = {
      {"sensor", "maintenance_km_left"}, {"sensor", "maintenance_days_left"}, {"binary_sensor", "maintenance_due"}, {"button", "maintenance_done"}};
  if (statsMaintEnabled()) {
    if (cfg.maintKm > 0)
      announce("sensor", "maintenance_km_left", "Maintenance in", sensor("maint_km", "km", "distance", nullptr, "mdi:oil"));
    if (cfg.maintDays > 0)
      announce("sensor", "maintenance_days_left", "Maintenance in days", sensor("maint_days", "d", "duration", nullptr, "mdi:calendar-clock"));
    announce("binary_sensor", "maintenance_due", "Maintenance due",
             String("\"stat_t\":\"") + kState + "\",\"val_tpl\":\"{{ value_json.maint_due }}\",\"dev_cla\":\"problem\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\",\"ic\":\"mdi:oil\"");
    announce("button", "maintenance_done", "Maintenance done", String("\"cmd_t\":\"") + cmd("maint_done") + "\",\"ic\":\"mdi:check-circle-outline\"");
  }
  for (auto& m : maint) {  // remove what does not apply
    bool keep = statsMaintEnabled();
    if (!strcmp(m.id, "maintenance_km_left")) keep = keep && cfg.maintKm > 0;
    if (!strcmp(m.id, "maintenance_days_left")) keep = keep && cfg.maintDays > 0;
    if (!keep) removeEntity(m.comp, m.id);
  }

  // firmware update (GitHub releases): install from HA
  announce("update", "firmware_update", "Firmware",
           String("\"stat_t\":\"") + kUpdate + "\",\"cmd_t\":\"" + cmd("update") +
               "\",\"pl_inst\":\"install\",\"dev_cla\":\"firmware\",\"ent_cat\":\"config\"");
  gDiscoverySent = true;
  publishUpdate();
  logf("MQTT: discovery published");
}

const char* resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "software restart (update/restart)";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout (power dip)";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "reset pin";
    default: return "unknown";
  }
}

String esc(const String& s) {
  String o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c >= 0x20) o += c;
  }
  return o;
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

  float speed = haveT && t.hasSpeed ? t.speedKmh : (haveS ? s.speedKmh() : 0);
  String j = "{";
  j += "\"connected\":\"" + String(conn ? "ON" : "OFF") + "\"";
  j += ",\"app\":\"" + String(relayAppConnected() ? "ON" : "OFF") + "\"";
  j += ",\"running\":\"" + String(speed > 0 ? "ON" : "OFF") + "\"";
  j += ",\"speed\":" + String(speed, 2);
  j += ",\"incline\":" + String(haveT && t.hasIncline ? t.inclinePct : (haveS ? (float)s.incline : 0), 1);
  j += ",\"distance\":" + String(haveT && t.hasDistance ? t.distanceM : (haveS ? s.distanceRaw : 0));
  j += ",\"elapsed\":" + String(haveT && t.hasElapsed ? t.elapsedS : (haveS ? s.seconds : 0));
  j += ",\"kcal\":" + String(haveT && t.hasEnergy ? t.kcalTotal : 0);
  uint8_t strap = 0;
  j += ",\"hr\":" + String(hrBpm(strap) ? strap : (haveT && t.hasHeartRate ? t.heartRate : (haveS ? s.heartRate : 0)));
  j += ",\"steps\":" + String(haveS ? s.steps : 0);
  j += ",\"fs_state\":\"" + String(!conn ? "disconnected" : haveS ? fitshow::stateName(s.state) : "unknown") + "\"";
  const Totals& tot = statsTotals();
  const Workout& lw = statsLastWorkout();
  j += ",\"tot_km\":" + String(tot.distanceM / 1000.0, 3) + ",\"tot_kcal\":" + String(tot.kcal, 0) +
       ",\"tot_h\":" + String(tot.timeS / 3600.0, 3) + ",\"tot_steps\":" + String(tot.steps) +
       ",\"workouts\":" + String(tot.workouts);
  // (always published, 0 until the first workout, so HA templates never see a missing key)
  j += ",\"last_km\":" + String(lw.distanceM / 1000.0, 2) + ",\"last_min\":" + String(lw.timeS / 60.0, 1) +
         ",\"last_kcal\":" + String(lw.kcal) + ",\"last_avg\":" + String(lw.avgKmh, 1);
  bool problem = haveS && (s.state == 5 || s.state == 6);
  if (haveS && s.hasCode && problem) { gLastCode = s.code; gHaveCode = true; }
  j += ",\"problem\":\"" + String(problem ? "ON" : "OFF") + "\"";
  j += ",\"fault_code\":\"" + String(!problem ? "none" : gHaveCode ? String(gLastCode) : "unknown") + "\"";
  if (speed >= 1.0f) {
    int ps = (int)(3600.0f / speed + 0.5f);
    char pace[12];
    snprintf(pace, sizeof(pace), "%d:%02d", ps / 60, ps % 60);
    j += ",\"pace\":\"" + String(pace) + "\"";
  } else {
    j += ",\"pace\":\"-\"";
  }
  // optional values: remember them once seen, always publish the last value afterwards
  if (haveT) {
    if (t.hasAvgSpeed) { gX.avgSpeed = t.avgSpeedKmh; gExtras |= X_AVG_SPEED; }
    if (t.hasElevation) { gX.elevUp = t.elevGainPosM / 10.0f; gExtras |= X_ELEVATION; }
    if (t.hasEnergy && t.kcalPerHour != 0xFFFF) { gX.kcalH = t.kcalPerHour; gExtras |= X_KCAL_H; }
    if (t.hasEnergy && t.kcalPerMin != 0xFF) { gX.kcalMin = t.kcalPerMin; gExtras |= X_KCAL_MIN; }
    if (t.hasMet) { gX.met = t.met; gExtras |= X_MET; }
    if (t.hasRemaining) { gX.remaining = t.remainingS; gExtras |= X_REMAINING; }
    if (t.hasForcePower) { gX.power = t.powerW; gX.force = t.forceN; gExtras |= X_POWER | X_FORCE; }
  }
  { uint8_t c; gX.cadence = podCadence(c) ? c : 0; if (podConnected()) gExtras |= X_CADENCE; }  // foot sensor
  { int pw = estimatedPowerW(); if (pw >= 0) { gX.power = pw; gExtras |= X_POWER; } }  // estimate (setting)
  String mach, train;
  treadmillFtmsStatus(mach, train);
  if (mach.length()) { gX.machine = mach; gExtras |= X_MACHINE; }
  if (train.length()) { gX.training = train; gExtras |= X_TRAINING; }
  if (gExtras & X_AVG_SPEED) j += ",\"avg_speed\":" + String(gX.avgSpeed, 2);
  if (gExtras & X_ELEVATION) j += ",\"elevation\":" + String(gX.elevUp, 1);
  if (gExtras & X_KCAL_H) j += ",\"kcal_h\":" + String(gX.kcalH);
  if (gExtras & X_KCAL_MIN) j += ",\"kcal_min\":" + String(gX.kcalMin);
  if (gExtras & X_MET) j += ",\"met\":" + String(gX.met, 1);
  if (gExtras & X_REMAINING) j += ",\"remaining\":" + String(gX.remaining);
  if (gExtras & X_POWER) j += ",\"power\":" + String(gX.power);
  if (gExtras & X_FORCE) j += ",\"force\":" + String(gX.force);
  if (gExtras & X_CADENCE) j += ",\"cadence\":" + String(gX.cadence);
  if (gExtras & X_MACHINE) j += ",\"machine\":\"" + esc(gX.machine) + "\"";
  if (gExtras & X_TRAINING) j += ",\"training\":\"" + esc(gX.training) + "\"";
  if (gExtras != gAnnounced) gDiscoverySent = false;  // a new value appeared: announce its sensor
  j += ",\"phase\":\"" + String(controlPhase()) + "\"";
  j += ",\"armed\":\"" + String(controlArmed() ? "ON" : "OFF") + "\"";
  j += ",\"require_arm\":\"" + String(cfg.requireArm ? "ON" : "OFF") + "\"";
  j += ",\"armed_left\":" + String(controlArmedLeftS());
  j += ",\"target_speed\":" + String(gWantSpeed, 1);
  j += ",\"target_incline\":" + String(gWantIncline);
  j += ",\"event\":\"" + esc(controlLastEvent()) + "\"";
  { String pr = programStateText(); j += ",\"program\":\"" + esc(pr.length() ? pr : String("none")) + "\""; }
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
  j += ",\"uptime\":" + String(millis() / 1000);
  j += ",\"heap\":" + String(ESP.getFreeHeap() / 1024);
  j += ",\"fw\":\"" FW_VERSION "\"";
  j += ",\"reset\":\"" + String(resetReason()) + "\"";
  j += ",\"mqtt_connects\":" + String(gConnects);
  j += ",\"ssid\":\"" + esc(WiFi.SSID()) + "\"";
  j += ",\"maint_due\":\"" + String(statsMaintDue() ? "ON" : "OFF") + "\"";
  if (cfg.maintKm > 0) j += ",\"maint_km\":" + String(max(0.0f, statsMaintKmLeft()), 1);
  int md = statsMaintDaysLeft();
  if (cfg.maintDays > 0) j += ",\"maint_days\":" + (md == INT32_MIN ? String("null") : String(max(0, md)));
  j += "}";
  gMqtt.publish(kState, j.c_str(), false);
}

// Commands from Home Assistant (treadmill_bridge/cmd/<name>). Belt commands go through control.cpp only.
void onMessage(char* topic, byte* payload, unsigned int len) {
  String t(topic);
  String v;
  for (unsigned int i = 0; i < len && i < 32; i++) v += (char)payload[i];
  v.trim();

  if (t == kHaStatus) {
    gHaOnline = v == "online";
    if (gHaOnline) gDiscoverySent = false;  // HA restarted: announce again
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
    gDiscoverySent = false;  // show or remove "Control armed"
  } else if (c == "arm") {
    if (v == "ON") controlArm();
    else { gStartedByHa = false; controlDisarm(); }
  } else if (c == "speed" || c == "incline") {
    if (c == "speed") gWantSpeed = constrain(v.toFloat(), 1.0f, controlMaxSpeed());
    else gWantIncline = constrain(v.toInt(), 0, controlMaxIncline());
    const char* ph = controlPhase();
    float spd = 0;
    int inc = 0;
    if (!strcmp(ph, "running") || !strcmp(ph, "starting")) {
      // Change only what HA changed: the other value stays at the bridge's current target (a program step, or a
      // change from the page), not at HA's own last value.
      if (c == "speed") gWantIncline = controlTargetIncline();
      else gWantSpeed = controlTargetSpeed();
      if (!controlSetTarget(gWantSpeed, gWantIncline, err)) logf("MQTT: target refused: %s", err.c_str());
    } else if (!strcmp(ph, "idle") && (relayAppConnected() || (controlReported(spd, inc) && spd > 0))) {
      // Started in an app or on the treadmill itself: change only what HA changed, keep the other value as the
      // treadmill reports it.
      if (controlReported(spd, inc)) {
        if (c == "speed") gWantIncline = inc;
        else gWantSpeed = spd >= 1.0f ? spd : gWantSpeed;
      }
      if (!controlSetTarget(gWantSpeed, gWantIncline, err)) logf("MQTT: target refused: %s", err.c_str());
    }
  } else if (c == "restart") {
    if (!strcmp(controlPhase(), "idle") && !relayAppConnected()) {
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
  String client = "treadmill-bridge-" + uid();
  bool ok = gMqtt.connect(client.c_str(), cfg.mqttUser.c_str(), cfg.mqttPass.c_str(), kAvail, 1, true, "offline");
  if (!ok) {
    logf("MQTT: connect to %s:%d failed (state %d)", cfg.mqttHost.c_str(), cfg.mqttPort, gMqtt.state());
    return;
  }
  gConnects++;
  logf("MQTT: connected to %s:%d", cfg.mqttHost.c_str(), cfg.mqttPort);
  gMqtt.publish(kAvail, "online", true);
  gMqtt.subscribe((String(kCmd) + "#").c_str());
  gMqtt.subscribe(kHaStatus);
  gHaOnline = true;
  gDiscoverySent = false;
}

}  // namespace

void mqttSetup() {
  gWantSpeed = cfg.startSpeed;
  if (cfg.mqttHost.length() == 0) {
    logf("MQTT: disabled (no host in settings)");
    return;
  }
  gMqtt.setServer(cfg.mqttHost.c_str(), cfg.mqttPort);
  gMqtt.setBufferSize(1536);
  gMqtt.setKeepAlive(15);
  gMqtt.setSocketTimeout(3);  // don't block the loop (and the safety checks) for long
  gMqtt.setCallback(onMessage);
}

void mqttLoop() {
  if (cfg.mqttHost.length() == 0) return;
  uint32_t now = millis();
  const char* ph = controlPhase();
  bool active = !strcmp(ph, "running") || !strcmp(ph, "starting");
  if (!active && strcmp(ph, "paused") && strcmp(ph, "stopping")) gStartedByHa = false;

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
  if (controlMaxSpeed() != announcedMax) { announcedMax = controlMaxSpeed(); gDiscoverySent = false; }
  if (!gDiscoverySent) sendDiscovery();

  // Heartbeat for a belt started from HA: only while the broker link AND HA are alive.
  if (gStartedByHa && gHaOnline && active && now - gLastBeat > 2000) {
    gLastBeat = now;
    controlHeartbeat();
  }

  static String lastUpd;
  String upd = updateLatest() + (updateBusy() ? "*" : "");
  if (upd != lastUpd) { lastUpd = upd; publishUpdate(); }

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

void mqttRediscover() { gDiscoverySent = false; }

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
