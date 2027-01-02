#pragma once
#include <Arduino.h>

// Who sets the incline: as the treadmill reports it; its motor, also when it reports none; the user by hand
// (manualInclinePct); nobody (always 0). With the last two the bridge never moves an incline motor.
enum InclineMode : uint8_t { INC_AUTO, INC_MOTOR, INC_HAND, INC_NONE };
enum ProgEnd : uint8_t { PROG_PAUSE, PROG_STOP, PROG_RUN };  // what the belt does at the end of a program

// Runtime settings, editable on the web page (Settings tab) and stored in flash (NVS namespace "tb").
// Defaults come from include/config.h / secrets.h. "Reset to defaults" erases the stored values.
struct Settings {
  // Bluetooth
  String bridgeName;      // the name apps see (max 29 chars)                    [restart]
  bool relayEnabled;      // pose as the treadmill for apps (relay.cpp)          [restart]
  uint8_t ftmsMode;       // FTMS for apps: 0 = auto (treadmill's own if it has one, else translated), 1 = always translate [restart]
  String treadmillAddr;   // only this treadmill ("" = automatic: the one from before, else the strongest)  [restart]
  // Control
  bool requireArm;        // START needs "Arm" first (off by default)
  float maxSpeed;         // km/h, 1..25 (FitShow sends the speed x10 in one byte)
  int maxIncline;         // 0..40
  uint8_t inclineMode;         // InclineMode, INC_AUTO by default
  float manualInclinePct;      // for INC_HAND: %, 0..40 (0.1 % steps)
  bool fixedIncline() const { return inclineMode == INC_HAND || inclineMode == INC_NONE; }  // instead of the treadmill's
  float fixedInclinePct() const { return inclineMode == INC_HAND ? manualInclinePct : 0; }
  String manualInclinePresets; // quick buttons in Settings, e.g. "0,2,4,6,8,10"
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
  String hostname;        // mDNS / DHCP name (<hostname>.local, max 32 chars)   [restart]
  bool hrEnabled;         // heart-rate strap on/off (default off)
  String hrAddr;          // heart-rate strap address ("" = off)
  bool podEnabled;        // foot sensor (Stryd, RunPod, …) on/off (default off)
  String podAddr;         // its address
  bool footpod;           // also act as a Bluetooth running footpod (RSC) for sports watches, default off [restart]
  bool hrToApps;          // send the strap's heart rate to apps (FitShow / FTMS / heart-rate service), default off [restart]
  int weightKg;           // body weight, for the running power estimate (default 75)
  int inclineScale;       // programs: incline strength in % (100 = as written; e.g. 50 for steep GPX routes)
  bool progManual;        // programs: a speed/incline change of your own holds until the next step (default off)
  uint8_t progEnd;        // the end of a program: PROG_PAUSE (default), PROG_STOP, or PROG_RUN = on at progEndKmh, flat
  float progEndKmh;       // speed after a program: for PROG_RUN, and for the resume after PROG_PAUSE (default 5)
  bool zwiftIncline;      // beta: Zwift sets the incline from the route's gradient (Wahoo run service; restart)
  int zwiftIntensity;     // % of Zwift's gradient that becomes incline (default 100)
  bool runPower;          // send estimated running power to apps (FTMS), Home Assistant and the web page (default on)
  float thresholdKmh;     // threshold speed: "100 %" in Zwift workout files (default 10)
  bool dircon;            // Wahoo Direct Connect: Zwift & co. over Wi-Fi (default off)        [restart]
  // Maintenance reminder (e.g. lubricate the belt): every maintKm km or maintDays days, 0 = off
  int maintKm;
  int maintDays;
  // Firmware updates: check GitHub (UPDATE_REPO) weekly (Sunday ~03:30, only while idle) for a newer release
  bool updateCheck;
  bool updateBeta;  // also offer pre-releases (beta channel)
  // Clock (for the workout history)
  String timezone;        // POSIX TZ, default Europe/Amsterdam
  // Web / OTA
  String adminPass;       // web login "admin" + Wi-Fi firmware upload           [restart for OTA]
  String wifiTreadmill;   // iFit Wi-Fi console address ("" = off: the treadmill is found over Bluetooth) [restart]
  bool simulator;         // with debug: a simulated treadmill instead of a real one; off again after a power cut [restart]
  bool debug;             // debug tools on the web page (raw FitShow command, raw links, every brand frame in the log); default off
  bool webLogin;          // ask for the password on the web pages (default on); OTA always needs it
  // Strava: the user's own API app (strava.com/settings/api)
  String stravaId;        // Client ID
  String stravaSecret;    // Client Secret (never returned, only whether it is set)
  bool stravaAuto;        // upload every workout (default on)
  // intervals.icu: personal API key (intervals.icu → Settings → Developer Settings)
  String icuKey;          // never returned, only whether it is set
  bool icuAuto;           // upload every workout (default on)
  // Runalyze: personal API token (runalyze.com → Settings → Personal API)
  String rnzToken;        // never returned, only whether it is set
  bool rnzAuto;
  // SportTracks / Smashrun: the user's own API client (credentials from the service), then a one-time "Connect"
  String stId, stSecret;  // secret never returned
  bool stAuto;
  String smId, smSecret;
  bool smAuto;
  // Webhook: POST of a JSON summary after every workout (empty = off)
  String whUrl;
  // Notification after every workout: "" (off), "ntfy", "pushover", "telegram"
  String ntfType;
  String ntfUrl;    // ntfy: topic address, e.g. https://ntfy.sh/my-topic
  String ntfToken;  // ntfy access token / Pushover app token / Telegram bot token (never returned)
  String ntfUser;   // Pushover user key / Telegram chat id
};

extern Settings cfg;

void settingsLoad();
// Applies the given key=value pairs (only known keys; values validated and clamped). Returns false and sets
// error on invalid input. restartNeeded is set when a [restart] setting changed.
bool settingsUpdate(const std::function<bool(const char* key, String& value)>& get, bool& restartNeeded, String& error);
void settingsReset();
void settingsSetRequireArm(bool on);  // from Home Assistant (switch "Arming required")
void settingsSetWifi(const String& ssid, const String& pass);  // from the setup page
void settingsSetHostname(const String& host);                  // from the setup page
bool settingsNormalizeHostname(const String& in, String& out, String& error);
void settingsSetAdminPassword(const String& pass);           // first start
void settingsJson(String& j);  // passwords are never returned, only whether they are set
void settingsBackupJson(String& j);  // like settingsJson, plus the Wi-Fi and MQTT passwords (not the admin password)
// Restores settings from a backup / settings JSON (flat keys, as settingsBackupJson writes them).
bool settingsFromJson(const String& json, bool& restartNeeded, String& error);
// Value of "key" in flat JSON text (string unescaped, numbers / true / false as text). False if missing.
bool jsonValue(const String& json, const char* key, String& out);
