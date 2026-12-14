// TreadmillBridge – stage 1 test firmware.
// Connects to the FitShow treadmill over BLE, reads info + status and logs
// everything (USB serial and http://treadmill-bridge.local/log).
// Can be updated over Wi-Fi. Belt control only via the guarded test-control mode (control.cpp).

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
#include "update.h"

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
