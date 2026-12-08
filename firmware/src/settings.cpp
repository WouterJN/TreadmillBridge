#include "settings.h"

#include <Preferences.h>

#include "config.h"
#include "bridge_json.h"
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
  cfg.hrToApps = prefs.getBool("hrapps", false);
  cfg.footpod = prefs.getBool("footpod", false);
  cfg.maintKm = prefs.getInt("maintkm", 300);
  cfg.maintDays = prefs.getInt("maintdays", 90);
  cfg.updateCheck = prefs.getBool("updchk", true);
  cfg.updateBeta = prefs.getBool("updbeta", false);
  cfg.timezone = prefs.getString("tz", "CET-1CEST,M3.5.0,M10.5.0/3");
  cfg.adminPass = prefs.getString("apass", OTA_PASSWORD);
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
  float f;
  if (!str("bridge_name", n.bridgeName, 29, true, false)) return false;
  if (get("hr_enabled", v)) n.hrEnabled = v == "1" || v == "true" || v == "on";
  if (get("footpod", v)) { bool b = v == "1" || v == "true" || v == "on"; restart |= b != n.footpod; n.footpod = b; }
  if (get("hr_to_apps", v)) { bool b = v == "1" || v == "true" || v == "on"; restart |= b != n.hrToApps; n.hrToApps = b; }
  if (get("update_check", v)) n.updateCheck = v == "1" || v == "true" || v == "on";
  if (get("update_beta", v)) n.updateBeta = v == "1" || v == "true" || v == "on";
  if (get("ftms_mode", v)) { uint8_t m = v == "translate" || v == "1" ? 1 : 0; restart |= m != n.ftmsMode; n.ftmsMode = m; }
  if (get("relay_enabled", v)) { bool b = v == "1" || v == "true" || v == "on"; restart |= b != n.relayEnabled; n.relayEnabled = b; }
  if (!str("treadmill_address", n.treadmillAddr, 17, true, true)) return false;
  n.treadmillAddr.toLowerCase();
  if (get("require_arm", v)) n.requireArm = v == "1" || v == "true" || v == "on";
  if (get("auto_stop", v)) n.autoStop = v == "1" || v == "true" || v == "on";
  f = n.maxSpeed;    if (!num("max_speed", 1, 18, f)) return false;     n.maxSpeed = roundf(f * 10) / 10;
  f = n.maxIncline;  if (!num("max_incline", 0, 15, f)) return false;   n.maxIncline = (int)f;
  f = n.maxRunMin;   if (!num("max_run_min", 0, 600, f)) return false;  n.maxRunMin = (int)f;
  f = n.heartbeatS;  if (!num("heartbeat_s", 5, 120, f)) return false;  n.heartbeatS = (int)f;
  f = n.startSpeed;  if (!num("start_speed", 1, 18, f)) return false;   n.startSpeed = roundf(f * 10) / 10;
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
  if (get("wifi_password", v) && v.length()) {
    if (v.length() < 8 || v.length() > 63) { error = "Wi-Fi password: 8–63 characters"; return false; }
    if (v != n.wifiPass) { n.wifiPass = v; restart = true; }
  }
  if (get("admin_password", v) && v.length()) {
    if (v.length() < 8) { error = "admin password: at least 8 characters"; return false; }
    if (v != n.adminPass) { n.adminPass = v; restart = true; }
  }
  f = n.maintKm;     if (!num("maint_km", 0, 5000, f)) return false;    n.maintKm = (int)f;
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
  prefs.putBool("hrapps", n.hrToApps);
  prefs.putBool("footpod", n.footpod);
  prefs.putInt("maintkm", n.maintKm);
  prefs.putInt("maintdays", n.maintDays);
  prefs.putBool("updchk", n.updateCheck);
  prefs.putBool("updbeta", n.updateBeta);
  prefs.putString("apass", n.adminPass);
  prefs.end();
  cfg = n;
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
  j += ",\"hr_to_apps\":" + String(cfg.hrToApps ? "true" : "false");
  j += ",\"footpod\":" + String(cfg.footpod ? "true" : "false");
  j += ",\"maint_km\":" + String(cfg.maintKm);
  j += ",\"maint_days\":" + String(cfg.maintDays);
  j += ",\"update_check\":" + String(cfg.updateCheck ? "true" : "false");
  j += ",\"update_beta\":" + String(cfg.updateBeta ? "true" : "false");
  j += ",\"wifi_password_set\":" + String(cfg.wifiPass.length() ? "true" : "false");
  j += ",\"mqtt_password_set\":" + String(cfg.mqttPass.length() ? "true" : "false");
  j += "}";
  return j;
}

String settingsBackupJson() {
  String j = settingsJson();
  j.remove(j.length() - 1);  // drop "}"
  j += ",\"wifi_password\":" + jsonStr(cfg.wifiPass) + ",\"mqtt_password\":" + jsonStr(cfg.mqttPass) + "}";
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
