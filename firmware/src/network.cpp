#include "network.h"

#include <ArduinoOTA.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include "config.h"
#include "control.h"
#include "dircon.h"
#include "log.h"
#include "mqtt.h"
#include "relay.h"
#include "settings.h"
#include "stats.h"
#include "web.h"

static bool gStarted = false;
static bool gOtaStarted = false;
static bool gApActive = false;  // Wi-Fi setup hotspot on
static String gApName;
static wl_status_t gLastWifi = WL_IDLE_STATUS;

const char* networkHostname() { return cfg.hostname.length() ? cfg.hostname.c_str() : BRIDGE_HOSTNAME; }

void networkOtaStart() {  // needs the admin password: called again when the setup page has set one
  if (gOtaStarted || !cfg.adminPass.length()) return;
  ArduinoOTA.setHostname(networkHostname());
  ArduinoOTA.setPassword(cfg.adminPass.c_str());
  ArduinoOTA.begin();  // also starts mDNS as <hostname>.local
  gOtaStarted = true;
}

// Once Wi-Fi (or the hotspot) is up: OTA, mDNS, the web server and the live push.
static void startServices() {
  const char* h = networkHostname();
  ArduinoOTA.setHostname(h);
  ArduinoOTA.onStart([]() { logf("OTA update starting"); });
  ArduinoOTA.onEnd([]() { logf("OTA update done, rebooting"); });
  ArduinoOTA.onError([](ota_error_t e) { logf("OTA error %u", (unsigned)e); });
  networkOtaStart();
  if (!gOtaStarted) {
    logf("OTA: off until an admin password is set at /setup");
    MDNS.begin(h);
  }
  MDNS.addService("http", "tcp", 80);
  dirconStartServices();
  webBegin();
  gStarted = true;
  logf("web: http://%s/ or http://%s.local/", WiFi.localIP().toString().c_str(), h);
}

void networkHostnameChanged() {
  const char* h = networkHostname();
  WiFi.setHostname(h);
  ArduinoOTA.setHostname(h);
  if (!gStarted) return;
  MDNS.end();
  MDNS.begin(h);
  if (gOtaStarted) MDNS.enableArduino(3232, cfg.adminPass.length() > 0);
  MDNS.addService("http", "tcp", 80);
  dirconAdvertiseMdns();
  logf("mDNS: http://%s.local/", h);
}

// ---------- Wi-Fi: station, with a setup hotspot as fallback ----------
//
// - Connects with the network from the settings, or (if none) the one stored in the ESP32 by an earlier firmware.
// - At the start a quick scan (1 to 2 s) before Bluetooth takes its share of the radio: then straight to the strongest
//   access point. A scan next to Bluetooth takes 5 to 10 s and can miss the one nearby.
// - No network configured, or no connection for kApFallbackMs: starts the open hotspot "TreadmillBridge-XXXX"
//   with a captive portal (any address opens /setup). The station keeps trying in the background.
// - Once connected again and nobody uses the hotspot, the hotspot is switched off.

static const uint32_t kApFallbackMs = 45000;
static const uint32_t kApOffAfterConnectMs = 60000;
static DNSServer gDns;
static uint32_t gLastConnected = 0;   // last time the station was connected (or boot)
static uint32_t gConnectedSince = 0;
static uint32_t gLastRetry = 0;
static bool gPinned = false;          // connecting (or connected) to one access point, not to "the strongest"

static bool haveStoredWifi() {
  if (cfg.wifiSsid.length()) return true;
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return false;
  return conf.sta.ssid[0] != 0;
}

static void startAp() {
  if (gApActive) return;
  uint64_t mac = ESP.getEfuseMac();
  char name[32];
  snprintf(name, sizeof(name), "TreadmillBridge-%04X", (unsigned)((mac >> 32) & 0xFFFF));
  gApName = name;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(name);  // open: the setup page itself is protected once an admin password exists
  delay(100);
  gDns.start(53, "*", WiFi.softAPIP());
  gApActive = true;
  logf("Wi-Fi setup hotspot '%s' started: connect and open http://%s/setup", name, WiFi.softAPIP().toString().c_str());
  if (!gStarted) startServices();
}

static void stopAp() {
  if (!gApActive) return;
  gDns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  gApActive = false;
  logf("Wi-Fi setup hotspot stopped");
}

static void beginStation() {
  gPinned = false;
  // Scan all channels and take the STRONGEST access point of the network (default: the first one found,
  // which with several access points can be a far one).
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  if (cfg.wifiSsid.length()) {
    WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
    logf("Wi-Fi: connecting to '%s'", cfg.wifiSsid.c_str());
    return;
  }
  // No network in the settings: reuse the credentials an earlier firmware stored in the ESP32.
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK && conf.sta.ssid[0]) {
    char ssid[33] = {0}, pass[65] = {0};
    memcpy(ssid, conf.sta.ssid, 32);
    memcpy(pass, conf.sta.password, 64);
    WiFi.begin(ssid, pass);
    logf("Wi-Fi: connecting to stored network '%s' (strongest access point)", ssid);
  } else {
    WiFi.begin();
    logf("Wi-Fi: connecting with the network stored in the ESP32");
  }
}

// Wi-Fi may drop for a few seconds: nobody walks (whoever started the belt) and no app is connected, over Bluetooth
// or over Wi-Fi.
static bool wifiMayDrop() {
  float spd = 0;
  int inc = 0;
  return controlIdle() && !relayAppConnected() && !dirconConnected() && !statsWorkoutActive() &&
         !(controlReported(spd, inc) && spd > 0);
}

// Roam check: the ESP32 does not roam by itself and an automatic reconnect can end up on a far access point.
// Shortly after connecting and then every 10 minutes (only with a weak signal, and while the belt and the app are
// idle): scan, and if an access point of the same network is clearly stronger, connect to that one (Wi-Fi drops for a
// few seconds).
static uint32_t gNextRoamCheck = 0;
static bool gRoamScanning = false;

static bool stationCredentials(String& ssid, String& pass) {
  if (cfg.wifiSsid.length()) { ssid = cfg.wifiSsid; pass = cfg.wifiPass; return true; }
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || !conf.sta.ssid[0]) return false;
  char s[33] = {0}, p[65] = {0};
  memcpy(s, conf.sta.ssid, 32);
  memcpy(p, conf.sta.password, 64);
  ssid = s;
  pass = p;
  return true;
}

// The strongest access point of ssid in the scan results, -1 = none.
static int strongest(int n, const String& ssid) {
  int best = -1;
  for (int i = 0; i < n; i++)
    if (WiFi.SSID(i) == ssid && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best))) best = i;
  return best;
}

// Connects to access point i of the scan results.
static void beginAt(int i, const String& ssid, const String& pass) {
  uint8_t bssid[6];
  memcpy(bssid, WiFi.BSSID(i), 6);
  const int ch = WiFi.channel(i);
  WiFi.scanDelete();
  WiFi.begin(ssid.c_str(), pass.c_str(), ch, bssid);
  gPinned = true;
}

// At the start, before Bluetooth runs. False: not seen (a hidden network, or out of range), nothing done.
static bool quickStart() {
  String ssid, pass;
  if (!stationCredentials(ssid, pass)) return false;
  const uint32_t t0 = millis();
  const int n = WiFi.scanNetworks(false, false, false, 60), best = strongest(n, ssid);
  if (best < 0) {
    WiFi.scanDelete();
    return false;
  }
  logf("Wi-Fi: connecting to '%s', access point %s (%d dBm, the strongest of a %lu ms scan)", ssid.c_str(),
       WiFi.BSSIDstr(best).c_str(), WiFi.RSSI(best), millis() - t0);
  beginAt(best, ssid, pass);
  return true;
}

static void roamLoop(uint32_t now) {
  if (WiFi.status() != WL_CONNECTED || gApActive) return;
  bool idle = wifiMayDrop();
  if (!gRoamScanning) {
    if (!idle || (int32_t)(now - gNextRoamCheck) < 0) return;
    if (WiFi.RSSI() > -65) {  // good enough: a scan keeps the radio busy for seconds, and the page waits
      gNextRoamCheck = now + 60000;
      return;
    }
    if (WiFi.scanComplete() == WIFI_SCAN_RUNNING) return;  // someone else is scanning (setup page)
    WiFi.scanDelete();
    if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) { gNextRoamCheck = now + 60000; return; }
    gRoamScanning = true;
    return;
  }
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  gRoamScanning = false;
  gNextRoamCheck = now + 600000;
  if (n <= 0) return;
  String cur = WiFi.SSID(), curBssid = WiFi.BSSIDstr();
  const int curRssi = WiFi.RSSI(), best = strongest(n, cur);
  if (best >= 0 && WiFi.BSSIDstr(best) != curBssid && WiFi.RSSI(best) > curRssi + 12 && idle) {
    String ssid, pass;
    if (stationCredentials(ssid, pass) && ssid == cur) {
      logf("Wi-Fi: switching to a stronger access point %s (%d dBm, now %d dBm on %s)", WiFi.BSSIDstr(best).c_str(),
           WiFi.RSSI(best), curRssi, curBssid.c_str());
      beginAt(best, ssid, pass);
      return;
    }
  }
  WiFi.scanDelete();
}

// Wi-Fi that says it is connected but carries nothing: seen once for 10 minutes, without any Wi-Fi event, while the
// MQTT broker could not be reached. After a minute of that (6 connects in a row found no broker) the bridge reconnects
// Wi-Fi itself: at most every 10 minutes, and only while nobody walks and no app is connected.
static void silentWifiLoop(uint32_t now) {
  static uint32_t lastTry = 0;
  static bool tried = false;
  if (WiFi.status() != WL_CONNECTED || gApActive || mqttUnreachableInARow() < 6) return;
  if (tried && now - lastTry < 600000) return;
  if (!wifiMayDrop()) return;
  tried = true;
  lastTry = now;
  logf("Wi-Fi: connected (%d dBm, access point %s, channel %d), but the MQTT broker was not found %u times in a row: "
       "reconnecting Wi-Fi", WiFi.RSSI(), WiFi.BSSIDstr().c_str(), WiFi.channel(), (unsigned)mqttUnreachableInARow());
  WiFi.reconnect();
}

void networkSetup() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(networkHostname());
  WiFi.setAutoReconnect(true);
  gLastConnected = millis();
  if (!haveStoredWifi()) {
    logf("Wi-Fi: no network configured");
    startAp();
  }
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t i) {  // runs in the Wi-Fi task
    const auto& d = i.wifi_sta_disconnected;
    logf("Wi-Fi: no longer at access point %02X:%02X:%02X:%02X:%02X:%02X (reason %u)", d.bssid[0], d.bssid[1], d.bssid[2],
         d.bssid[3], d.bssid[4], d.bssid[5], d.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  if (!quickStart()) return beginStation();  // always try: harmless when nothing is stored
  // Bluetooth starts right after this and would disturb the connecting: normally done in 1 to 2 s.
  for (const uint32_t t0 = millis(); WiFi.status() != WL_CONNECTED && millis() - t0 < 4000;) delay(10);
}

void networkLoop() {
  uint32_t now = millis();
  wl_status_t st = WiFi.status();
  if (st != gLastWifi) {
    gLastWifi = st;
    if (st == WL_CONNECTED) {
      logf("Wi-Fi connected to '%s' (%d dBm, access point %s, channel %d), IP %s", WiFi.SSID().c_str(), WiFi.RSSI(),
           WiFi.BSSIDstr().c_str(), WiFi.channel(), WiFi.localIP().toString().c_str());
      gConnectedSince = now;
      gNextRoamCheck = now + 30000;
      networkClockStart();  // for the workout history
      if (!gStarted) startServices();
    } else {
      logf("Wi-Fi status %d", (int)st);
    }
  }
  if (st == WL_CONNECTED) {
    gLastConnected = now;
    if (gApActive && now - gConnectedSince > kApOffAfterConnectMs && WiFi.softAPgetStationNum() == 0) stopAp();
  } else {
    if (gPinned && now - gLastConnected > 12000) {  // that access point is gone, or refuses: any other one will do
      logf("Wi-Fi: no connection to the chosen access point, trying them all");
      WiFi.disconnect();
      beginStation();
    }
    if (!gApActive && now - gLastConnected > kApFallbackMs) {
      logf("Wi-Fi: no connection for %u s", (unsigned)(kApFallbackMs / 1000));
      startAp();
    }
    // Keep trying in the background, but not while someone is using the hotspot (retries hop channels).
    if (gApActive && haveStoredWifi() && WiFi.softAPgetStationNum() == 0 && now - gLastRetry > 30000) {
      gLastRetry = now;
      beginStation();
    }
  }
  roamLoop(now);
  silentWifiLoop(now);
  if (gApActive) gDns.processNextRequest();
  if (gStarted) {
    if (gOtaStarted) ArduinoOTA.handle();
    webLoop();
  }
}

bool networkHotspotOn() { return gApActive; }

bool networkFromHotspot(const WiFiClient& c) {
  if (!gApActive) return false;
  if (WiFi.status() != WL_CONNECTED) return true;  // there is no other way in
  const IPAddress ap = WiFi.softAPIP(), to = c.localIP(), from = c.remoteIP();
  return to == ap || (from[0] == ap[0] && from[1] == ap[1] && from[2] == ap[2]);
}

void networkClockStart() {
  static char router[16];  // the time client keeps only the pointer
  strlcpy(router, WiFi.gatewayIP().toString().c_str(), sizeof(router));
  configTzTime(cfg.timezone.c_str(), "pool.ntp.org", router);
}

void networkWifiJson(String& j) {
  put(j, "{\"connected\":%,\"ssid\":\"%\",\"ip\":\"%\",\"hostname\":\"%\",\"rssi\":%,\"hotspot\":%,\"hotspot_name\":\"%\",\"password_set\":%}",
      {WiFi.status() == WL_CONNECTED, esc(WiFi.SSID()), WiFi.localIP().toString(), esc(networkHostname()), WiFi.RSSI(),
       gApActive, gApName, cfg.adminPass.length() > 0});
}
