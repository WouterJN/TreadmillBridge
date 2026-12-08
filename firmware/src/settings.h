#pragma once
#include <Arduino.h>

// Runtime settings, editable on the web page (Settings tab) and stored in flash (NVS namespace "tb").
// Defaults come from include/config.h / secrets.h. "Reset to defaults" erases the stored values.
struct Settings {
  // Bluetooth
  String bridgeName;      // advertised to the FitShow app (max 29 chars)        [restart]
  bool relayEnabled;
  uint8_t ftmsMode;       // FTMS for apps: 0 = auto (treadmill's own if it has one, else translated), 1 = always translate      // pose as the treadmill for the FitShow app            [restart]
  String treadmillAddr;   // lock onto this treadmill ("" = first FitShow/FTMS)   [restart]
  // Control
  bool requireArm;        // START needs "Arm" first (off by default)
  float maxSpeed;         // km/h, 1..18
  int maxIncline;         // 0..15
  int maxRunMin;          // 0 = no limit
  bool autoStop;          // stop the belt when the controller goes silent (off by default; on for bridges set up before 0.16)
  int heartbeatS;         // ... after this long (5..120)
  float startSpeed;       // km/h used when Start is pressed without a target
  String speedPresets;    // "2,3,4,5,6,8,10,12"
  String inclinePresets;  // "0,2,4,6,8,10,15"
  // Home Assistant (MQTT)                                                       [restart]
  String mqttHost;        // "" = MQTT off
  int mqttPort;
  String mqttUser;
  String mqttPass;
  // Wi-Fi ("" = use the network stored in the ESP32 by an earlier firmware)       [restart]
  String wifiSsid;
  String wifiPass;
  bool hrEnabled;         // heart-rate strap on/off (default off)
  String hrAddr;          // heart-rate strap address ("" = off)
  bool footpod;           // also act as a Bluetooth running footpod (RSC) for sports watches, default off [restart]
  bool hrToApps;          // send the strap's heart rate to apps (FitShow / FTMS / heart-rate service), default off [restart]
  // Maintenance reminder (e.g. lubricate the belt): every maintKm km or maintDays days, 0 = off
  int maintKm;
  int maintDays;
  // Firmware updates: check GitHub (UPDATE_REPO) once a day for a newer release
  bool updateCheck;
  bool updateBeta;  // also offer pre-releases (beta channel)
  // Clock (for the workout history)
  String timezone;        // POSIX TZ, default Europe/Amsterdam
  // Web / OTA
  String adminPass;       // web login "admin" + Wi-Fi firmware upload           [restart for OTA]
};

extern Settings cfg;

void settingsLoad();
// Applies the given key=value pairs (only known keys; values validated and clamped). Returns false and sets
// error on invalid input. restartNeeded is set when a [restart] setting changed.
bool settingsUpdate(const std::function<bool(const char* key, String& value)>& get, bool& restartNeeded, String& error);
void settingsReset();
void settingsSetRequireArm(bool on);
void settingsSetWifi(const String& ssid, const String& pass);  // from the setup page
void settingsSetAdminPassword(const String& pass);           // first start  // from Home Assistant (switch "Arming required")
String settingsJson();  // passwords are never returned, only whether they are set
String settingsBackupJson();  // like settingsJson, plus the Wi-Fi and MQTT passwords (not the admin password)
// Restores settings from a backup / settings JSON (flat keys, as settingsBackupJson writes them).
bool settingsFromJson(const String& json, bool& restartNeeded, String& error);
// Value of "key" in flat JSON text (string unescaped, numbers / true / false as text). False if missing.
bool jsonValue(const String& json, const char* key, String& out);
