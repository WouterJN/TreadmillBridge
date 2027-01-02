#include "settings.h"

#include <Preferences.h>
#include <cstddef>

#include "config.h"
#include "bridge_json.h"
#include "json.h"
#include "live.h"
#include "log.h"
#include "treadmill.h"

#ifndef TREADMILL_ADDRESS
#define TREADMILL_ADDRESS ""
#endif

Settings cfg;

namespace {

Preferences prefs;

// Every setting once: how it is called in the web API and in the flash (NVS namespace "tb"), and its default. Loading,
// saving and the settings JSON (in this order) all follow this table.
enum Type : uint8_t { BOOL, U8, INT, FLOAT, TEXT, SECRET };  // SECRET: the API only tells whether it is set
struct Item {
  const char* name;  // in the API; for a secret: what it is called in a backup
  const char* key;
  Type type;
  uint16_t at;  // where in Settings
  union {
    long num;   // default; FLOAT: x 10
    const char* text;
  };
  const char* set;  // a secret: name of the "is set" flag
  bool* b(Settings& s) const { return (bool*)((char*)&s + at); }
  uint8_t* u(Settings& s) const { return (uint8_t*)((char*)&s + at); }
  int* i(Settings& s) const { return (int*)((char*)&s + at); }
  float* f(Settings& s) const { return (float*)((char*)&s + at); }
  String* t(Settings& s) const { return (String*)((char*)&s + at); }
};
#define AT(field) (uint16_t)offsetof(Settings, field)
#define TEXT_DEFAULT(x) {.text = x}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
const Item kItems[] = {
    {"bridge_name", "name", TEXT, AT(bridgeName), TEXT_DEFAULT(BRIDGE_NAME), nullptr},
    {"relay_enabled", "relay", BOOL, AT(relayEnabled), {RELAY_ENABLED}, nullptr},
    {"ftms_mode", "ftmsmode", U8, AT(ftmsMode), {0}, nullptr},
    {"treadmill_address", "addr", TEXT, AT(treadmillAddr), TEXT_DEFAULT(TREADMILL_ADDRESS), nullptr},
    {"require_arm", "reqarm", BOOL, AT(requireArm), {0}, nullptr},  // off by default: Start works without arming
    {"max_speed", "maxspd", FLOAT, AT(maxSpeed), {(long)(TEST_MAX_SPEED_KMH * 10 + 0.5)}, nullptr},
    {"max_incline", "maxinc", INT, AT(maxIncline), {TEST_MAX_INCLINE}, nullptr},
    {"incline_mode", "incmode", U8, AT(inclineMode), {INC_AUTO}, nullptr},
    {"manual_incline_pct", "manincv", FLOAT, AT(manualInclinePct), {0}, nullptr},
    {"manual_incline_presets", "manincp", TEXT, AT(manualInclinePresets), TEXT_DEFAULT("0,2,4,6,8,10"), nullptr},
    {"max_run_min", "maxrun", INT, AT(maxRunMin), {TEST_MAX_RUN_S / 60}, nullptr},
    {"auto_stop", "autostop", BOOL, AT(autoStop), {0}, nullptr},  // see settingsLoad
    {"heartbeat_s", "hb", INT, AT(heartbeatS), {TEST_HEARTBEAT_S}, nullptr},
    {"start_speed", "startspd", FLOAT, AT(startSpeed), {(long)(TEST_START_SPEED_KMH * 10 + 0.5)}, nullptr},
    {"speed_presets", "spdpre", TEXT, AT(speedPresets), TEXT_DEFAULT("2,3,4,5,6,8,10,12"), nullptr},
    {"incline_presets", "incpre", TEXT, AT(inclinePresets), TEXT_DEFAULT("0,2,4,6,8,10,15"), nullptr},
    {"mqtt_host", "mhost", TEXT, AT(mqttHost), TEXT_DEFAULT(MQTT_HOST), nullptr},
    {"mqtt_port", "mport", INT, AT(mqttPort), {MQTT_PORT}, nullptr},
    {"mqtt_user", "muser", TEXT, AT(mqttUser), TEXT_DEFAULT(MQTT_USER), nullptr},
    {"wifi_ssid", "wssid", TEXT, AT(wifiSsid), TEXT_DEFAULT(WIFI_SSID), nullptr},
    {"hostname", "host", TEXT, AT(hostname), TEXT_DEFAULT(BRIDGE_HOSTNAME), nullptr},
    {"timezone", "tz", TEXT, AT(timezone), TEXT_DEFAULT("CET-1CEST,M3.5.0,M10.5.0/3"), nullptr},
    {"hr_enabled", "hren", BOOL, AT(hrEnabled), {0}, nullptr},
    {"hr_address", "hraddr", TEXT, AT(hrAddr), TEXT_DEFAULT(""), nullptr},
    {"pod_enabled", "poden", BOOL, AT(podEnabled), {0}, nullptr},
    {"pod_address", "podaddr", TEXT, AT(podAddr), TEXT_DEFAULT(""), nullptr},
    {"hr_to_apps", "hrapps", BOOL, AT(hrToApps), {0}, nullptr},
    {"footpod", "footpod", BOOL, AT(footpod), {0}, nullptr},
    {"maint_km", "maintkm", INT, AT(maintKm), {300}, nullptr},
    {"weight_kg", "weight", INT, AT(weightKg), {75}, nullptr},
    {"run_power", "runpow", BOOL, AT(runPower), {1}, nullptr},
    {"zwift_incline", "zwinc", BOOL, AT(zwiftIncline), {0}, nullptr},
    {"zwift_intensity", "zwint", INT, AT(zwiftIntensity), {100}, nullptr},
    {"incline_scale", "inclsc", INT, AT(inclineScale), {100}, nullptr},
    {"prog_manual", "progman", BOOL, AT(progManual), {0}, nullptr},
    {"prog_end", "progact", U8, AT(progEnd), {PROG_PAUSE}, nullptr},  // see settingsLoad
    {"prog_end_kmh", "progend", FLOAT, AT(progEndKmh), {50}, nullptr},
    {"threshold_kmh", "thresh", FLOAT, AT(thresholdKmh), {100}, nullptr},
    {"dircon", "dircon", BOOL, AT(dircon), {0}, nullptr},
    {"maint_days", "maintdays", INT, AT(maintDays), {90}, nullptr},
    {"update_check", "updchk", BOOL, AT(updateCheck), {1}, nullptr},
    {"update_beta", "updbeta", BOOL, AT(updateBeta), {0}, nullptr},
    {"web_login", "weblogin", BOOL, AT(webLogin), {1}, nullptr},
    {"simulator", "sim", BOOL, AT(simulator), {0}, nullptr},
    {"debug", "debug", BOOL, AT(debug), {0}, nullptr},
    {"wifi_treadmill", "wifitm", TEXT, AT(wifiTreadmill), TEXT_DEFAULT(""), nullptr},
    {"strava_client_id", "stvid", TEXT, AT(stravaId), TEXT_DEFAULT(""), nullptr},
    {"strava_auto", "stvauto", BOOL, AT(stravaAuto), {1}, nullptr},
    {"icu_auto", "icuauto", BOOL, AT(icuAuto), {1}, nullptr},
    {"icu_api_key", "icukey", SECRET, AT(icuKey), TEXT_DEFAULT(""), "icu_key_set"},
    {"strava_client_secret", "stvsec", SECRET, AT(stravaSecret), TEXT_DEFAULT(""), "strava_secret_set"},
    {"runalyze_auto", "rnzauto", BOOL, AT(rnzAuto), {1}, nullptr},
    {"runalyze_token", "rnztok", SECRET, AT(rnzToken), TEXT_DEFAULT(""), "runalyze_token_set"},
    {"sporttracks_client_id", "stid", TEXT, AT(stId), TEXT_DEFAULT(""), nullptr},
    {"sporttracks_auto", "stauto", BOOL, AT(stAuto), {1}, nullptr},
    {"sporttracks_client_secret", "stsec", SECRET, AT(stSecret), TEXT_DEFAULT(""), "sporttracks_secret_set"},
    {"smashrun_client_id", "smid", TEXT, AT(smId), TEXT_DEFAULT(""), nullptr},
    {"smashrun_auto", "smauto", BOOL, AT(smAuto), {1}, nullptr},
    {"smashrun_client_secret", "smsec", SECRET, AT(smSecret), TEXT_DEFAULT(""), "smashrun_secret_set"},
    {"webhook_url", "whurl", TEXT, AT(whUrl), TEXT_DEFAULT(""), nullptr},
    {"notify_type", "ntftype", TEXT, AT(ntfType), TEXT_DEFAULT(""), nullptr},
    {"notify_url", "ntfurl", TEXT, AT(ntfUrl), TEXT_DEFAULT(""), nullptr},
    {"notify_user", "ntfuser", TEXT, AT(ntfUser), TEXT_DEFAULT(""), nullptr},
    {"notify_token", "ntftok", SECRET, AT(ntfToken), TEXT_DEFAULT(""), "notify_token_set"},
    {"wifi_password", "wpass", SECRET, AT(wifiPass), TEXT_DEFAULT(WIFI_PASSWORD), "wifi_password_set"},
    {"mqtt_password", "mpass", SECRET, AT(mqttPass), TEXT_DEFAULT(MQTT_PASSWORD), "mqtt_password_set"},
    {nullptr, "apass", SECRET, AT(adminPass), TEXT_DEFAULT(OTA_PASSWORD), nullptr},  // never in the API or a backup
};
#pragma GCC diagnostic pop
#undef AT
#undef TEXT_DEFAULT

const char* const kProgEnd[] = {"pause", "stop", "run"};  // prog_end in the API, as enum ProgEnd
const char* const kIncline[] = {"auto", "motor", "hand", "none"};  // incline_mode, as enum InclineMode

// Writes one setting, unless the flash already has this value (was).
void store(const Item& it, Settings& now, Settings& was, bool all) {
  switch (it.type) {
    case BOOL: if (all || *it.b(now) != *it.b(was)) prefs.putBool(it.key, *it.b(now)); break;
    case U8: if (all || *it.u(now) != *it.u(was)) prefs.putUChar(it.key, *it.u(now)); break;
    case INT: if (all || *it.i(now) != *it.i(was)) prefs.putInt(it.key, *it.i(now)); break;
    case FLOAT: if (all || *it.f(now) != *it.f(was)) prefs.putFloat(it.key, *it.f(now)); break;
    case TEXT:
    case SECRET: if (all || *it.t(now) != *it.t(was)) prefs.putString(it.key, *it.t(now)); break;
  }
}

// "2, 3,4.5" -> "2,3,4.5" (numbers in range only)
bool cleanList(const String& in, float lo, float hi, String& out) {
  out = "";
  int start = 0;
  while (start <= (int)in.length()) {
    int comma = in.indexOf(',', start);
    if (comma < 0) comma = in.length();
    String part = in.substring(start, comma);
    part.trim();
    if (part.length()) {
      float v = part.toFloat();
      if (!(v >= lo && v <= hi)) return false;
      if (out.length()) out += ",";
      out += (v == (int)v) ? String((int)v) : String(v, 1);
    }
    start = comma + 1;
  }
  return true;
}

}  // namespace

// Reads every setting (the default for keys never saved). Called at boot and after a reset.
void settingsLoad() {
  prefs.begin("tb", true);
  for (const Item& it : kItems) switch (it.type) {
      case BOOL: *it.b(cfg) = prefs.getBool(it.key, it.num); break;
      case U8: *it.u(cfg) = prefs.getUChar(it.key, it.num); break;
      case INT: *it.i(cfg) = prefs.getInt(it.key, it.num); break;
      case FLOAT: *it.f(cfg) = prefs.getFloat(it.key, it.num / 10.0f); break;
      case TEXT:
      case SECRET: *it.t(cfg) = prefs.getString(it.key, it.text); break;
    }
  // Auto-stop: off on new bridges (the user's choice). Bridges whose settings were saved before it could be switched
  // off (they have "hb") keep it on, so an update never silently removes a safety stop.
  if (!prefs.isKey("autostop")) cfg.autoStop = prefs.isKey("hb");
  // Before 0.21.4 there was only "Stop after a program" on or off: off = runs on, and that stays. On becomes a pause.
  if (!prefs.isKey("progact") && !prefs.getBool("progstop", true)) cfg.progEnd = PROG_RUN;
  prefs.end();
  if (!cfg.hostname.length()) cfg.hostname = BRIDGE_HOSTNAME;
  // Never left on by accident: power off and on (usually together with the treadmill) ends the simulation, also
  // for every later restart (only changed values are saved, so the flash must hear it now).
  if (cfg.simulator && esp_reset_reason() == ESP_RST_POWERON) {
    cfg.simulator = false;
    prefs.begin("tb", false);
    prefs.putBool("sim", false);
    prefs.end();
  }
  logf("settings loaded (name '%s', max %.1f km/h, incline %d, MQTT %s)", cfg.bridgeName.c_str(), cfg.maxSpeed,
       cfg.maxIncline, cfg.mqttHost.length() ? cfg.mqttHost.c_str() : "off");
}

void settingsReset() {
  prefs.begin("tb", false);
  prefs.clear();
  prefs.end();
  logf("settings reset to firmware defaults");
  settingsLoad();
}

// Applies the key=value pairs that get() returns (web form, JSON restore) to a copy of cfg; validates every value
// (lengths, ranges, allowed characters) and stops at the first bad one with a readable error. Secrets: an empty
// value keeps the stored one. Only when all is valid is the copy saved to NVS and made current.
// restartNeeded: a changed setting that is only read at boot (Bluetooth services, MQTT, Wi-Fi, ...).
bool settingsUpdate(const std::function<bool(const char*, String&)>& get, bool& restartNeeded, String& error) {
  Settings n = cfg;
  String v;
  bool restart = false;
  auto str = [&](const char* k, String& field, size_t maxLen, bool needsRestart, bool allowEmpty) -> bool {
    if (!get(k, v)) return true;
    v.trim();
    if (v.length() > maxLen) { error = String(k) + ": too long (max " + maxLen + ")"; return false; }
    if (!allowEmpty && v.length() == 0) { error = String(k) + ": may not be empty"; return false; }
    if (v != field) { field = v; restart |= needsRestart; }
    return true;
  };
  auto num = [&](const char* k, float lo, float hi, float& out) -> bool {
    if (!get(k, v)) return true;
    v.trim();
    float x = v.toFloat();
    if (v.length() == 0 || !(x >= lo && x <= hi)) { error = String(k) + ": must be " + String((long)lo) + "–" + String((long)hi); return false; }
    out = x;
    return true;
  };
  // On/off settings: "1", "true" or "on" = on, anything else = off. needsRestart: a change takes effect after a restart.
  auto flag = [&](const char* k, bool& field, bool needsRestart) {
    if (!get(k, v)) return;
    bool b = v == "1" || v == "true" || v == "on";
    if (b != field) restart |= needsRestart;
    field = b;
  };
  float f;
  if (!str("bridge_name", n.bridgeName, 29, true, false)) return false;
  flag("hr_enabled", n.hrEnabled, false);
  flag("pod_enabled", n.podEnabled, false);
  flag("footpod", n.footpod, true);
  flag("run_power", n.runPower, false);
  flag("zwift_incline", n.zwiftIncline, true);
  flag("prog_manual", n.progManual, false);
  if (get("prog_end", v)) {
    int k = 0;
    while (k < 3 && v != kProgEnd[k]) k++;
    if (k == 3) { error = "prog_end: pause, stop or run"; return false; }
    n.progEnd = (uint8_t)k;
  } else if (get("prog_stop", v)) {  // a backup or script from before 0.21.4
    if (v != "1" && v != "true" && v != "on") n.progEnd = PROG_RUN;
    else if (n.progEnd == PROG_RUN) n.progEnd = PROG_PAUSE;
  }
  flag("dircon", n.dircon, true);
  flag("hr_to_apps", n.hrToApps, true);
  flag("update_check", n.updateCheck, false);
  flag("update_beta", n.updateBeta, false);
  if (get("ftms_mode", v)) { uint8_t m = v == "translate" || v == "1" ? 1 : 0; restart |= m != n.ftmsMode; n.ftmsMode = m; }
  flag("relay_enabled", n.relayEnabled, true);
  if (!str("treadmill_address", n.treadmillAddr, 17, true, true)) return false;
  n.treadmillAddr.toLowerCase();
  flag("require_arm", n.requireArm, false);
  flag("auto_stop", n.autoStop, false);
  f = n.maxSpeed;    if (!num("max_speed", 1, 25, f)) return false;     n.maxSpeed = roundf(f * 10) / 10;
  f = n.maxIncline;  if (!num("max_incline", 0, 40, f)) return false;   n.maxIncline = (int)f;
  if (get("incline_mode", v)) {
    size_t k = 0;
    while (k < 4 && v != kIncline[k]) k++;
    if (k == 4) { error = "incline_mode: auto, motor, hand or none"; return false; }
    n.inclineMode = (uint8_t)k;
  }
  f = n.manualInclinePct; if (!num("manual_incline_pct", 0, 40, f)) return false; n.manualInclinePct = roundf(f * 10) / 10;
  if (get("manual_incline_presets", v) && !cleanList(v, 0, 40, n.manualInclinePresets)) { error = "manual incline presets: numbers 0–40"; return false; }
  f = n.maxRunMin;   if (!num("max_run_min", 0, 600, f)) return false;  n.maxRunMin = (int)f;
  f = n.heartbeatS;  if (!num("heartbeat_s", 5, 120, f)) return false;  n.heartbeatS = (int)f;
  f = n.startSpeed;  if (!num("start_speed", 1, 18, f)) return false;   n.startSpeed = roundf(f * 10) / 10;
  f = n.progEndKmh;  if (!num("prog_end_kmh", 1, 18, f)) return false;  n.progEndKmh = roundf(f * 10) / 10;
  if (get("speed_presets", v) && !cleanList(v, 1, 25, n.speedPresets)) { error = "speed presets: numbers 1–25"; return false; }
  if (get("incline_presets", v) && !cleanList(v, 0, 40, n.inclinePresets)) { error = "incline presets: numbers 0–40"; return false; }
  if (!str("mqtt_host", n.mqttHost, 64, true, true)) return false;
  f = n.mqttPort;    if (!num("mqtt_port", 1, 65535, f)) return false;
  if ((int)f != n.mqttPort) { n.mqttPort = (int)f; restart = true; }
  if (!str("mqtt_user", n.mqttUser, 64, true, true)) return false;
  if (get("mqtt_password", v) && v.length()) { if (v != n.mqttPass) { n.mqttPass = v; restart = true; } }  // empty = keep
  if (!str("wifi_ssid", n.wifiSsid, 32, true, true)) return false;
  if (get("hostname", v)) {
    String h;
    if (!settingsNormalizeHostname(v, h, error)) return false;
    if (h != n.hostname) { n.hostname = h; restart = true; }
  }
  if (!str("timezone", n.timezone, 48, false, false)) return false;
  if (!str("hr_address", n.hrAddr, 17, false, true)) return false;
  n.hrAddr.toLowerCase();
  if (!str("pod_address", n.podAddr, 17, false, true)) return false;
  n.podAddr.toLowerCase();
  if (get("wifi_password", v) && v.length()) {
    if (v.length() < 8 || v.length() > 63) { error = "Wi-Fi password: 8–63 characters"; return false; }
    if (v != n.wifiPass) { n.wifiPass = v; restart = true; }
  }
  if (get("admin_password", v) && v.length()) {
    if (v.length() < 8 || v.length() > 64) { error = "admin password: 8–64 characters"; return false; }  // the login check breaks above ~120
    if (v != n.adminPass) { n.adminPass = v; restart = true; }
  }
  flag("web_login", n.webLogin, false);
  flag("debug", n.debug, false);
  flag("simulator", n.simulator, true);
  if (!str("wifi_treadmill", n.wifiTreadmill, 64, true, true)) return false;
  for (char ch : n.wifiTreadmill)
    if (!isalnum((unsigned char)ch) && ch != '.' && ch != ':' && ch != '-') {
      error = "Wi-Fi treadmill: an address such as 192.168.1.50 or console.local";
      return false;
    }
  flag("strava_auto", n.stravaAuto, false);
  if (!str("strava_client_id", n.stravaId, 12, false, true)) return false;
  for (char c : n.stravaId)
    if (!isdigit((unsigned char)c)) { error = "Strava Client ID: digits only"; return false; }
  if (get("strava_client_secret", v) && v.length()) {  // empty = keep
    v.trim();
    if (v.length() > 64) { error = "Strava Client Secret: too long"; return false; }
    for (char c : v)
      if (!isalnum((unsigned char)c)) { error = "Strava Client Secret: letters and digits only"; return false; }
    n.stravaSecret = v;
  }
  flag("icu_auto", n.icuAuto, false);
  if (get("icu_api_key", v)) {  // empty = keep, "-" = remove
    v.trim();
    if (v == "-") n.icuKey = "";
    else if (v.length()) {
      if (v.length() > 64) { error = "intervals.icu API key: too long"; return false; }
      for (char c : v)
        if (!isalnum((unsigned char)c)) { error = "intervals.icu API key: letters and digits only"; return false; }
      n.icuKey = v;
    }
  }
  // a secret: empty = keep, "-" = remove; only letters, digits and the extra characters given
  auto secret = [&](const char* k, const char* label, String& field, size_t maxLen, const char* extra) -> bool {
    if (!get(k, v)) return true;
    v.trim();
    if (v == "-") { field = ""; return true; }
    if (!v.length()) return true;
    if (v.length() > maxLen) { error = String(label) + ": too long"; return false; }
    for (char c : v)
      if (!isalnum((unsigned char)c) && !strchr(extra, c)) { error = String(label) + ": unexpected character '" + c + "'"; return false; }
    field = v;
    return true;
  };
  auto plain = [&](const char* k, const char* label, String& field, size_t maxLen, const char* extra) -> bool {
    if (!get(k, v)) return true;
    v.trim();
    if (v.length() > maxLen) { error = String(label) + ": too long"; return false; }
    for (char c : v)
      if (!isalnum((unsigned char)c) && !strchr(extra, c)) { error = String(label) + ": unexpected character '" + c + "'"; return false; }
    field = v;
    return true;
  };
  auto url = [&](const char* k, const char* label, String& field) -> bool {
    if (!get(k, v)) return true;
    v.trim();
    if (v.length() && !v.startsWith("http://") && !v.startsWith("https://")) { error = String(label) + ": must start with http:// or https://"; return false; }
    if (v.length() > 200) { error = String(label) + ": too long"; return false; }
    for (char c : v)
      if (c <= ' ' || c == '"' || c == '\\' || c == '<' || c == '>' || (uint8_t)c > 126) { error = String(label) + ": unexpected character"; return false; }
    field = v;
    return true;
  };
  flag("runalyze_auto", n.rnzAuto, false);
  if (!secret("runalyze_token", "Runalyze token", n.rnzToken, 200, "._-")) return false;
  flag("sporttracks_auto", n.stAuto, false);
  if (!plain("sporttracks_client_id", "SportTracks client id", n.stId, 64, "._-")) return false;
  if (!secret("sporttracks_client_secret", "SportTracks client secret", n.stSecret, 128, "._-")) return false;
  flag("smashrun_auto", n.smAuto, false);
  if (!plain("smashrun_client_id", "Smashrun client id", n.smId, 64, "._-")) return false;
  if (!secret("smashrun_client_secret", "Smashrun client secret", n.smSecret, 128, "._-")) return false;
  if (!url("webhook_url", "Webhook address", n.whUrl)) return false;
  if (get("notify_type", v)) {
    v.trim();
    if (v != "" && v != "ntfy" && v != "pushover" && v != "telegram") { error = "notify_type: ntfy, pushover, telegram or empty"; return false; }
    n.ntfType = v;
  }
  if (!url("notify_url", "ntfy topic address", n.ntfUrl)) return false;
  if (!secret("notify_token", "Notification token", n.ntfToken, 128, "._:-")) return false;
  if (!plain("notify_user", "Notification user / chat id", n.ntfUser, 64, "_-@")) return false;
  f = n.maintKm;     if (!num("maint_km", 0, 5000, f)) return false;    n.maintKm = (int)f;
  f = n.weightKg;    if (!num("weight_kg", 20, 250, f)) return false;   n.weightKg = (int)(f + 0.5f);
  f = n.inclineScale; if (!num("incline_scale", 0, 200, f)) return false; n.inclineScale = (int)(f + 0.5f);
  f = n.zwiftIntensity; if (!num("zwift_intensity", 0, 200, f)) return false; n.zwiftIntensity = (int)(f + 0.5f);
  f = n.thresholdKmh; if (!num("threshold_kmh", 3, 25, f)) return false; n.thresholdKmh = f;
  f = n.maintDays;   if (!num("maint_days", 0, 730, f)) return false;   n.maintDays = (int)f;
  if (n.startSpeed > n.maxSpeed) n.startSpeed = n.maxSpeed;

  prefs.begin("tb", false);
  // Only what changed; everything the first time (and when an update brought new settings), so that other defaults in
  // a later firmware change nothing on this bridge.
  constexpr uint8_t kCount = sizeof(kItems) / sizeof(kItems[0]);
  const bool all = prefs.getUChar("count", 0) != kCount;
  for (const Item& it : kItems) store(it, n, cfg, all);
  if (all) prefs.putUChar("count", kCount);
  prefs.end();
  bool loginTighter = (n.webLogin && !cfg.webLogin) || n.adminPass != cfg.adminPass;
  cfg = n;
  treadmillSettingsChanged();
  if (loginTighter) liveCloseAll();  // open live pages must log in again
  restartNeeded = restart;
  logf("settings saved%s", restart ? " (restart needed for some changes)" : "");
  return true;
}

void settingsSetRequireArm(bool on) {
  if (cfg.requireArm == on) return;
  cfg.requireArm = on;
  prefs.begin("tb", false);
  prefs.putBool("reqarm", on);
  prefs.end();
  logf("settings: arming %s", on ? "required" : "NOT required");
}

void settingsSetWifi(const String& ssid, const String& pass) {
  cfg.wifiSsid = ssid;
  cfg.wifiPass = pass;
  prefs.begin("tb", false);
  prefs.putString("wssid", ssid);
  prefs.putString("wpass", pass);
  prefs.end();
  logf("settings: Wi-Fi network set to '%s'", ssid.c_str());
}

void settingsSetHostname(const String& host) {
  cfg.hostname = host;
  prefs.begin("tb", false);
  prefs.putString("host", host);
  prefs.end();
  logf("settings: hostname set to '%s'", host.c_str());
}

bool settingsNormalizeHostname(const String& in, String& out, String& error) {
  String v = in;
  v.trim();
  v.toLowerCase();
  if (!v.length()) {
    out = BRIDGE_HOSTNAME;
    return true;
  }
  if (v.endsWith(".local")) v.remove(v.length() - 6);
  if (!v.length() || v.length() > 32) {
    error = "hostname: 1–32 characters";
    return false;
  }
  if (v[0] == '-' || v[v.length() - 1] == '-') {
    error = "hostname: may not start or end with '-'";
    return false;
  }
  for (char c : v) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
      error = "hostname: letters, digits and '-' only";
      return false;
    }
  }
  out = v;
  return true;
}

void settingsSetAdminPassword(const String& pass) {
  cfg.adminPass = pass;
  prefs.begin("tb", false);
  prefs.putString("apass", pass);
  prefs.end();
  logf("settings: admin password set");
}

static void toJson(String& j, bool secrets) {
  j.reserve(j.length() + 1600);
  const char* sep = "{";
  for (const Item& it : kItems) {
    if (!it.name) continue;
    put(j, "%\"%\":", {sep, it.type == SECRET ? it.set : it.name});
    sep = ",";
    switch (it.type) {
      case BOOL: put(j, "%", {*it.b(cfg)}); break;
      case U8: put(j, "\"%\"", {it.u(cfg) == &cfg.progEnd ? kProgEnd[cfg.progEnd % 3] : it.u(cfg) == &cfg.inclineMode ? kIncline[cfg.inclineMode % 4] : cfg.ftmsMode ? "translate" : "auto"}); break;
      case INT: put(j, "%", {*it.i(cfg)}); break;
      case FLOAT: put(j, "%", {{*it.f(cfg), 1}}); break;
      case TEXT: put(j, "\"%\"", {esc(*it.t(cfg))}); break;
      case SECRET:
        put(j, "%", {it.t(cfg)->length() > 0});
        if (secrets) put(j, ",\"%\":\"%\"", {it.name, esc(*it.t(cfg))});
        break;
    }
  }
  put(j, "}");
}

void settingsJson(String& j) { toJson(j, false); }
void settingsBackupJson(String& j) { toJson(j, true); }

bool jsonValue(const String& json, const char* key, String& out) {
  std::string v;
  if (!bridge::jsonValue(json.c_str(), json.length(), key, v)) return false;
  out = v.c_str();
  return true;
}

bool settingsFromJson(const String& json, bool& restartNeeded, String& error) {
  auto get = [&json](const char* k, String& v) -> bool { return jsonValue(json, k, v); };
  return settingsUpdate(get, restartNeeded, error);
}
