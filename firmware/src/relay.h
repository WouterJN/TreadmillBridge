#pragma once
#include <Arduino.h>

// RELAY (stage 2): the ESP32 is a BLE *server* that looks like the treadmill to the FitShow app
// (same advertisement except the name, same 180A / FFF0 / FTMS layout), and passes everything
// 1:1 between the app and the real treadmill. See docs/fitshow-app-analysis.md for why this works.
//
// Advertising only runs while the bridge is connected to the treadmill.

void relaySetup();  // after NimBLEDevice::init()
void relayLoop();   // forwards queued app writes to the treadmill

// ---- called by treadmill.cpp ----
void relaySetTreadmillAdvertisement(const uint8_t* payload, size_t len);  // raw ADV (+scan response) as scanned
void relaySetValue(uint16_t uuid16, const uint8_t* data, size_t len);     // 180A / FTMS readable values
void relayTreadmillReady(bool ready);                                     // start/stop advertising
void relayFromTreadmill(uint8_t src, const uint8_t* data, size_t len);    // notifications → app (src = treadmill Source)

bool relayAppConnected();
bool relayFitshowAppActive();  // an app is using the FitShow service (wrote to FFF2 in the last 5 s)
bool relayFtmsTranslated();    // FTMS for apps is made by the bridge from FitShow data
String relayStateText();
