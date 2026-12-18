// TreadmillBridge: an ESP32 between a treadmill and its users.
//
// Module map (each .h has the details):
//   treadmill.cpp  BLE client: finds / connects to the treadmill, decodes FitShow, FTMS, WalkingPad, brands
//   relay.cpp      BLE server: looks like the treadmill to apps (FitShow app 1:1, FTMS apps passthrough/translated)
//   control.cpp    the ONLY way the bridge moves the belt (web, Home Assistant, programs): limits, STOP always,
//                  heartbeat auto-stop
//   network.cpp    Wi-Fi, setup hotspot, mDNS, OTA;  web.cpp  web server, pages + JSON API
//   live.cpp       WebSocket push to the page;  ca.cpp  root certificates for uploads and updates
//   mqtt.cpp       Home Assistant (MQTT discovery);  dircon.cpp  FTMS over Wi-Fi for Zwift & co.
//   stats.cpp      totals, history, workout tracks;  program.cpp  workout programs
//   strava.cpp     uploads / notifications after a workout;  fwupdate.cpp  firmware updates from GitHub
//   hr.cpp, pod.cpp  heart-rate strap and foot sensor (extra BLE clients);  wifitm.cpp  iFit Wi-Fi console
//   settings.cpp   runtime settings in NVS;  health.cpp  crash-loop rollback;  log.cpp  log ring buffer
//
// Everything runs from loop(): the BLE callbacks only queue data, the loop decodes it. No module blocks for long,
// except a treadmill connect (up to 10 s); updates and Strava uploads restart into a mode without Bluetooth.

#include <Arduino.h>

#include "control.h"
#include "health.h"
#include "hr.h"
#include "pod.h"
#include "improv_serial.h"
#include "log.h"
#include "mqtt.h"
#include "network.h"
#include "program.h"
#include "dircon.h"
#include "relay.h"
#include "settings.h"
#include "stats.h"
#include "strava.h"
#include "treadmill.h"
#include "fwupdate.h"

#include "config.h"  // includes secrets.h if present (optional)

void setup() {
  Serial.begin(115200);
  delay(200);
  logInit();
  logf("TreadmillBridge " FW_VERSION " starting");
  if (psramFound()) logf("PSRAM: %u kB (blocks over 4 kB go there)", (unsigned)(ESP.getPsramSize() / 1024));
  healthSetup();  // may switch back to the previous firmware after a crash loop
  settingsLoad();  // before everything that uses cfg
  updateSetup();
  if (updateModePending()) updateModeRun();  // check / install without Bluetooth, then restart (never returns)
  statsSetup();
  programSetup();
  stravaSetup();
  if (stravaModePending()) stravaModeRun();  // upload to Strava without Bluetooth, then restart (never returns)
  networkSetup();
  improvLoop();  // the browser installer asks right after the restart
  treadmillSetup();
  relaySetup();  // after treadmillSetup (NimBLEDevice::init)
  improvLoop();
  mqttSetup();
  dirconSetup();
}

void loop() {
  networkLoop();
  improvLoop();
  treadmillLoop();
  relayLoop();
  mqttLoop();
  statsLoop();
  healthLoop();
  hrLoop();
  podLoop();
  updateLoop();
  stravaLoop();
  programLoop();
  dirconLoop();
  controlLoop();  // safety checks run every loop
  delay(2);
}
