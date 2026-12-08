// TreadmillBridge – stage 1 test firmware.
// Connects to the FitShow treadmill over BLE, reads info + status and logs
// everything (USB serial and http://treadmill-bridge.local/log).
// Can be updated over Wi-Fi. Belt control only via the guarded test-control mode (control.cpp).

#include <Arduino.h>

#include "control.h"
#include "health.h"
#include "hr.h"
#include "log.h"
#include "mqtt.h"
#include "network.h"
#include "relay.h"
#include "settings.h"
#include "stats.h"
#include "treadmill.h"
#include "update.h"

#include "config.h"  // includes secrets.h if present (optional)

void setup() {
  Serial.begin(115200);
  delay(200);
  logInit();
  logf("TreadmillBridge " FW_VERSION " starting");
  healthSetup();  // may switch back to the previous firmware after a crash loop
  settingsLoad();  // before everything that uses cfg
  updateSetup();
  if (updateModePending()) updateModeRun();  // check / install without Bluetooth, then restart (never returns)
  statsSetup();
  networkSetup();
  treadmillSetup();
  relaySetup();  // after treadmillSetup (NimBLEDevice::init)
  mqttSetup();
}

void loop() {
  networkLoop();
  treadmillLoop();
  relayLoop();
  mqttLoop();
  statsLoop();
  healthLoop();
  hrLoop();
  updateLoop();
  controlLoop();  // safety checks run every loop
  delay(2);
}
