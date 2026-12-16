#include "settings.h"

#include <Preferences.h>

#include "config.h"
#include "bridge_json.h"
#include "live.h"
#include "log.h"

#ifndef TREADMILL_ADDRESS
#define TREADMILL_ADDRESS ""
#endif

Settings cfg;

namespace {

Preferences prefs;

String jsonStr(const String& s) {
  String o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c >= 0x20) o += c;
  }
  return o + "\"";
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
      if (v < lo || v > hi) return false;
      if (out.length()) out += ",";
      out += (v == (int)v) ? String((int)v) : String(v, 1);
    }
    start = comma + 1;
  }
  return true;
}

}  // namespace

// Reads every setting from NVS namespace "tb" (defaults from config.h for keys never saved). Called at boot and
// after a reset.
void settingsLoad() {
  prefs.begin("tb", true);
  cfg.bridgeName = prefs.getString("name", BRIDGE_NAME);
  cfg.relayEnabled = prefs.getBool("relay", RELAY_ENABLED);
  cfg.ftmsMode = prefs.getUChar("ftmsmode", 0);
  cfg.treadmillAddr = prefs.getString("addr", TREADMILL_ADDRESS);
  cfg.requireArm = prefs.getBool("reqarm", false);  // off by default: Start works without arming
  cfg.maxSpeed = prefs.getFloat("maxspd", TEST_MAX_SPEED_KMH);
  cfg.maxIncline = prefs.getInt("maxinc", TEST_MAX_INCLINE);
  cfg.maxRunMin = prefs.getInt("maxrun", TEST_MAX_RUN_S / 60);
  // Auto-stop: off on new bridges (the user's choice). Bridges whose settings were saved before it could be switched
  // off (they have "hb") keep it on, so an update never silently removes a safety stop.
  cfg.autoStop = prefs.isKey("autostop") ? prefs.getBool("autostop", false) : prefs.isKey("hb");
  cfg.heartbeatS = prefs.getInt("hb", TEST_HEARTBEAT_S);
  cfg.startSpeed = prefs.getFloat("startspd", TEST_START_SPEED_KMH);
  cfg.speedPresets = prefs.getString("spdpre", "2,3,4,5,6,8,10,12");
  cfg.inclinePresets = prefs.getString("incpre", "0,2,4,6,8,10,15");
  cfg.mqttHost = prefs.getString("mhost", MQTT_HOST);
  cfg.mqttPort = prefs.getInt("mport", MQTT_PORT);
  cfg.mqttUser = prefs.getString("muser", MQTT_USER);
  cfg.mqttPass = prefs.getString("mpass", MQTT_PASSWORD);
  cfg.wifiSsid = prefs.getString("wssid", WIFI_SSID);
  cfg.wifiPass = prefs.getString("wpass", WIFI_PASSWORD);
  cfg.hrEnabled = prefs.getBool("hren", false);
  cfg.hrAddr = prefs.getString("hraddr", "");
  cfg.podEnabled = prefs.getBool("poden", false);
  cfg.podAddr = prefs.getString("podaddr", "");
  cfg.hrToApps = prefs.getBool("hrapps", false);
  cfg.footpod = prefs.getBool("footpod", false);
  cfg.maintKm = prefs.getInt("maintkm", 300);
  cfg.weightKg = prefs.getInt("weight", 75);
  cfg.runPower = prefs.getBool("runpow", true);
  cfg.zwiftIncline = prefs.getBool("zwinc", false);
  cfg.zwiftIntensity = prefs.getInt("zwint", 100);
  cfg.inclineScale = prefs.getInt("inclsc", 100);
  cfg.progManual = prefs.getBool("progman", false);
  cfg.progStop = prefs.getBool("progstop", true);
  cfg.progEndKmh = prefs.getFloat("progend", 5.0f);
  cfg.thresholdKmh = prefs.getFloat("thresh", 10.0f);
  cfg.dircon = prefs.getBool("dircon", false);
  cfg.maintDays = prefs.getInt("maintdays", 90);
  cfg.updateCheck = prefs.getBool("updchk", true);
  cfg.updateBeta = prefs.getBool("updbeta", false);
  cfg.timezone = prefs.getString("tz", "CET-1CEST,M3.5.0,M10.5.0/3");
  cfg.adminPass = prefs.getString("apass", OTA_PASSWORD);
  cfg.webLogin = prefs.getBool("weblogin", true);
  cfg.debug = prefs.getBool("debug", false);
  cfg.wifiTreadmill = prefs.getString("wifitm", "");
  cfg.stravaId = prefs.getString("stvid", "");
  cfg.stravaSecret = prefs.getString("stvsec", "");
  cfg.stravaAuto = prefs.getBool("stvauto", true);
  cfg.icuKey = prefs.getString("icukey", "");
  cfg.icuAuto = prefs.getBool("icuauto", true);
  cfg.rnzToken = prefs.getString("rnztok", "");
  cfg.rnzAuto = prefs.getBool("rnzauto", true);
  cfg.stId = prefs.getString("stid", "");
  cfg.stSecret = prefs.getString("stsec", "");
  cfg.stAuto = prefs.getBool("stauto", true);
  cfg.smId = prefs.getString("smid", "");
  cfg.smSecret = prefs.getString("smsec", "");
  cfg.smAuto = prefs.getBool("smauto", true);
  cfg.whUrl = prefs.getString("whurl", "");
  cfg.ntfType = prefs.getString("ntftype", "");
  cfg.ntfUrl = prefs.getString("ntfurl", "");
  cfg.ntfToken = prefs.getString("ntftok", "");
  cfg.ntfUser = prefs.getString("ntfuser", "");
  prefs.end();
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
    if (v.length() == 0 || x < lo || x > hi) { error = String(k) + ": must be " + String((long)lo) + "–" + String((long)hi); return false; }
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
  flag("prog_stop", n.progStop, false);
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
  f = n.maxSpeed;    if (!num("max_speed", 1, 18, f)) return false;     n.maxSpeed = roundf(f * 10) / 10;
  f = n.maxIncline;  if (!num("max_incline", 0, 15, f)) return false;   n.maxIncline = (int)f;
  f = n.maxRunMin;   if (!num("max_run_min", 0, 600, f)) return false;  n.maxRunMin = (int)f;
  f = n.heartbeatS;  if (!num("heartbeat_s", 5, 120, f)) return false;  n.heartbeatS = (int)f;
  f = n.startSpeed;  if (!num("start_speed", 1, 18, f)) return false;   n.startSpeed = roundf(f * 10) / 10;
  f = n.progEndKmh;  if (!num("prog_end_kmh", 1, 18, f)) return false;  n.progEndKmh = roundf(f * 10) / 10;
  if (get("speed_presets", v) && !cleanList(v, 1, 18, n.speedPresets)) { error = "speed presets: numbers 1–18"; return false; }
  if (get("incline_presets", v) && !cleanList(v, 0, 15, n.inclinePresets)) { error = "incline presets: numbers 0–15"; return false; }
  if (!str("mqtt_host", n.mqttHost, 64, true, true)) return false;
  f = n.mqttPort;    if (!num("mqtt_port", 1, 65535, f)) return false;
  if ((int)f != n.mqttPort) { n.mqttPort = (int)f; restart = true; }
  if (!str("mqtt_user", n.mqttUser, 64, true, true)) return false;
  if (get("mqtt_password", v) && v.length()) { if (v != n.mqttPass) { n.mqttPass = v; restart = true; } }  // empty = keep
  if (!str("wifi_ssid", n.wifiSsid, 32, true, true)) return false;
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
    if (v.length() < 8) { error = "admin password: at least 8 characters"; return false; }
    if (v != n.adminPass) { n.adminPass = v; restart = true; }
  }
  flag("web_login", n.webLogin, false);
  flag("debug", n.debug, false);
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
  prefs.putString("name", n.bridgeName);
  prefs.putBool("relay", n.relayEnabled);
  prefs.putUChar("ftmsmode", n.ftmsMode);
  prefs.putString("addr", n.treadmillAddr);
  prefs.putBool("reqarm", n.requireArm);
  prefs.putFloat("maxspd", n.maxSpeed);
  prefs.putInt("maxinc", n.maxIncline);
  prefs.putInt("maxrun", n.maxRunMin);
  prefs.putBool("autostop", n.autoStop);
  prefs.putInt("hb", n.heartbeatS);
  prefs.putFloat("startspd", n.startSpeed);
  prefs.putString("spdpre", n.speedPresets);
  prefs.putString("incpre", n.inclinePresets);
  prefs.putString("mhost", n.mqttHost);
  prefs.putInt("mport", n.mqttPort);
  prefs.putString("muser", n.mqttUser);
  prefs.putString("mpass", n.mqttPass);
  prefs.putString("wssid", n.wifiSsid);
  prefs.putString("wpass", n.wifiPass);
  prefs.putString("tz", n.timezone);
  prefs.putBool("hren", n.hrEnabled);
  prefs.putString("hraddr", n.hrAddr);
  prefs.putBool("poden", n.podEnabled);
  prefs.putString("podaddr", n.podAddr);
  prefs.putBool("hrapps", n.hrToApps);
  prefs.putBool("footpod", n.footpod);
  prefs.putInt("maintkm", n.maintKm);
  prefs.putInt("weight", n.weightKg);
  prefs.putBool("runpow", n.runPower);
  prefs.putBool("zwinc", n.zwiftIncline);
  prefs.putInt("zwint", n.zwiftIntensity);
  prefs.putInt("inclsc", n.inclineScale);
  prefs.putBool("progman", n.progManual);
  prefs.putBool("progstop", n.progStop);
  prefs.putFloat("progend", n.progEndKmh);
  prefs.putFloat("thresh", n.thresholdKmh);
  prefs.putBool("dircon", n.dircon);
  prefs.putInt("maintdays", n.maintDays);
  prefs.putBool("updchk", n.updateCheck);
  prefs.putBool("updbeta", n.updateBeta);
  prefs.putString("apass", n.adminPass);
  prefs.putBool("weblogin", n.webLogin);
  prefs.putBool("debug", n.debug);
  prefs.putString("wifitm", n.wifiTreadmill);
  prefs.putString("stvid", n.stravaId);
  prefs.putString("stvsec", n.stravaSecret);
  prefs.putBool("stvauto", n.stravaAuto);
  prefs.putString("icukey", n.icuKey);
  prefs.putBool("icuauto", n.icuAuto);
  prefs.putString("rnztok", n.rnzToken);
  prefs.putBool("rnzauto", n.rnzAuto);
  prefs.putString("stid", n.stId);
  prefs.putString("stsec", n.stSecret);
  prefs.putBool("stauto", n.stAuto);
  prefs.putString("smid", n.smId);
  prefs.putString("smsec", n.smSecret);
  prefs.putBool("smauto", n.smAuto);
  prefs.putString("whurl", n.whUrl);
  prefs.putString("ntftype", n.ntfType);
  prefs.putString("ntfurl", n.ntfUrl);
  prefs.putString("ntftok", n.ntfToken);
  prefs.putString("ntfuser", n.ntfUser);
  prefs.end();
  bool loginTighter = (n.webLogin && !cfg.webLogin) || n.adminPass != cfg.adminPass;
  cfg = n;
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

void settingsSetAdminPassword(const String& pass) {
  cfg.adminPass = pass;
  prefs.begin("tb", false);
  prefs.putString("apass", pass);
  prefs.end();
  logf("settings: admin password set");
}

String settingsJson() {
  String j = "{";
  j += "\"bridge_name\":" + jsonStr(cfg.bridgeName);
  j += ",\"relay_enabled\":" + String(cfg.relayEnabled ? "true" : "false");
  j += ",\"ftms_mode\":\"" + String(cfg.ftmsMode ? "translate" : "auto") + "\"";
  j += ",\"treadmill_address\":" + jsonStr(cfg.treadmillAddr);
  j += ",\"require_arm\":" + String(cfg.requireArm ? "true" : "false");
  j += ",\"max_speed\":" + String(cfg.maxSpeed, 1);
  j += ",\"max_incline\":" + String(cfg.maxIncline);
  j += ",\"max_run_min\":" + String(cfg.maxRunMin);
  j += ",\"auto_stop\":" + String(cfg.autoStop ? "true" : "false");
  j += ",\"heartbeat_s\":" + String(cfg.heartbeatS);
  j += ",\"start_speed\":" + String(cfg.startSpeed, 1);
  j += ",\"speed_presets\":" + jsonStr(cfg.speedPresets);
  j += ",\"incline_presets\":" + jsonStr(cfg.inclinePresets);
  j += ",\"mqtt_host\":" + jsonStr(cfg.mqttHost);
  j += ",\"mqtt_port\":" + String(cfg.mqttPort);
  j += ",\"mqtt_user\":" + jsonStr(cfg.mqttUser);
  j += ",\"wifi_ssid\":" + jsonStr(cfg.wifiSsid);
  j += ",\"timezone\":" + jsonStr(cfg.timezone);
  j += ",\"hr_enabled\":" + String(cfg.hrEnabled ? "true" : "false");
  j += ",\"hr_address\":" + jsonStr(cfg.hrAddr);
  j += ",\"pod_enabled\":" + String(cfg.podEnabled ? "true" : "false");
  j += ",\"pod_address\":" + jsonStr(cfg.podAddr);
  j += ",\"hr_to_apps\":" + String(cfg.hrToApps ? "true" : "false");
  j += ",\"footpod\":" + String(cfg.footpod ? "true" : "false");
  j += ",\"maint_km\":" + String(cfg.maintKm);
  j += ",\"weight_kg\":" + String(cfg.weightKg);
  j += ",\"run_power\":" + String(cfg.runPower ? "true" : "false");
  j += ",\"zwift_incline\":" + String(cfg.zwiftIncline ? "true" : "false");
  j += ",\"zwift_intensity\":" + String(cfg.zwiftIntensity);
  j += ",\"incline_scale\":" + String(cfg.inclineScale);
  j += ",\"prog_manual\":" + String(cfg.progManual ? "true" : "false");
  j += ",\"prog_stop\":" + String(cfg.progStop ? "true" : "false");
  j += ",\"prog_end_kmh\":" + String(cfg.progEndKmh, 1);
  j += ",\"threshold_kmh\":" + String(cfg.thresholdKmh, 1);
  j += ",\"dircon\":" + String(cfg.dircon ? "true" : "false");
  j += ",\"maint_days\":" + String(cfg.maintDays);
  j += ",\"update_check\":" + String(cfg.updateCheck ? "true" : "false");
  j += ",\"update_beta\":" + String(cfg.updateBeta ? "true" : "false");
  j += ",\"web_login\":" + String(cfg.webLogin ? "true" : "false");
  j += ",\"debug\":" + String(cfg.debug ? "true" : "false");
  j += ",\"wifi_treadmill\":" + jsonStr(cfg.wifiTreadmill);
  j += ",\"strava_client_id\":" + jsonStr(cfg.stravaId);
  j += ",\"strava_auto\":" + String(cfg.stravaAuto ? "true" : "false");
  j += ",\"icu_auto\":" + String(cfg.icuAuto ? "true" : "false");
  j += ",\"icu_key_set\":" + String(cfg.icuKey.length() ? "true" : "false");
  j += ",\"strava_secret_set\":" + String(cfg.stravaSecret.length() ? "true" : "false");
  j += ",\"runalyze_auto\":" + String(cfg.rnzAuto ? "true" : "false");
  j += ",\"runalyze_token_set\":" + String(cfg.rnzToken.length() ? "true" : "false");
  j += ",\"sporttracks_client_id\":" + jsonStr(cfg.stId);
  j += ",\"sporttracks_auto\":" + String(cfg.stAuto ? "true" : "false");
  j += ",\"sporttracks_secret_set\":" + String(cfg.stSecret.length() ? "true" : "false");
  j += ",\"smashrun_client_id\":" + jsonStr(cfg.smId);
  j += ",\"smashrun_auto\":" + String(cfg.smAuto ? "true" : "false");
  j += ",\"smashrun_secret_set\":" + String(cfg.smSecret.length() ? "true" : "false");
  j += ",\"webhook_url\":" + jsonStr(cfg.whUrl);
  j += ",\"notify_type\":" + jsonStr(cfg.ntfType);
  j += ",\"notify_url\":" + jsonStr(cfg.ntfUrl);
  j += ",\"notify_user\":" + jsonStr(cfg.ntfUser);
  j += ",\"notify_token_set\":" + String(cfg.ntfToken.length() ? "true" : "false");
  j += ",\"wifi_password_set\":" + String(cfg.wifiPass.length() ? "true" : "false");
  j += ",\"mqtt_password_set\":" + String(cfg.mqttPass.length() ? "true" : "false");
  j += "}";
  return j;
}

String settingsBackupJson() {
  String j = settingsJson();
  j.remove(j.length() - 1);  // drop "}"
  j += ",\"wifi_password\":" + jsonStr(cfg.wifiPass) + ",\"mqtt_password\":" + jsonStr(cfg.mqttPass) +
       ",\"strava_client_secret\":" + jsonStr(cfg.stravaSecret) +
       ",\"icu_api_key\":" + jsonStr(cfg.icuKey) + ",\"runalyze_token\":" + jsonStr(cfg.rnzToken) +
       ",\"sporttracks_client_secret\":" + jsonStr(cfg.stSecret) + ",\"smashrun_client_secret\":" + jsonStr(cfg.smSecret) +
       ",\"notify_token\":" + jsonStr(cfg.ntfToken) + "}";
  return j;
}

bool jsonValue(const String& json, const char* key, String& out) {
  std::string v;
  if (!bridge::jsonValue(std::string(json.c_str(), json.length()), key, v)) return false;
  out = v.c_str();
  return true;
}

bool settingsFromJson(const String& json, bool& restartNeeded, String& error) {
  auto get = [&json](const char* k, String& v) -> bool { return jsonValue(json, k, v); };
  return settingsUpdate(get, restartNeeded, error);
}
