#pragma once
#include <Arduino.h>

void relayZwiftJson(String& j);  // Zwift hills (beta): last gradient and the incline set; "null" when off

#include <string>

// RELAY: the ESP32 is a BLE *server* that looks like the treadmill to apps (same advertisement except the name,
// same 180A / FFF0 / FTMS layout). FitShow traffic passes 1:1 between the app and the treadmill; FTMS passes 1:1
// too, or is made from the treadmill's status for treadmills without FTMS (see relay.cpp). Advertising only runs
// while the bridge is connected to the treadmill.

void relaySetup();  // after NimBLEDevice::init()
void relayLoop();   // forwards queued app writes to the treadmill
void relaySettingsChanged();  // refresh FTMS features/ranges after settings change

// ---- called by treadmill.cpp ----
void relaySetTreadmillAdvertisement(const uint8_t* payload, size_t len);  // raw ADV (+scan response) as scanned
void relaySetValue(uint16_t uuid16, const uint8_t* data, size_t len);     // 180A / FTMS readable values
void relayTreadmillReady(bool ready);                                     // start/stop advertising
void relayFromTreadmill(uint8_t src, const uint8_t* data, size_t len);    // notifications → app (src = treadmill Source)

bool relayAppConnected();       // anything is connected, also a watch: do not restart or drop Wi-Fi now
bool relayAppInControl();       // an app that may run the belt itself; a watch that only reads the footpod is none
bool relayRoomForSensor();      // a Bluetooth connection is free for a strap or foot sensor (one is kept for the treadmill)
bool relayFitshowAppActive();  // an app is using the FitShow service (wrote to FFF2 in the last 5 s)
bool relayFtmsTranslated();    // FTMS for apps is made by the bridge from FitShow data
String relayStateText();

// Estimated running power (W) from speed, incline and the weight setting; -1 when the setting is off or the
// treadmill reports its own power.
int estimatedPowerW();

// ---- Wahoo Direct Connect (dircon.cpp): FTMS over Wi-Fi uses the same values and control point ----
bool relayReadValue(uint16_t uuid16, std::string& out);          // readable FTMS values (2ACC, 2AD4, 2AD5, 2AD3)
void relayDirconWrite(const uint8_t* data, size_t len);           // a write to the FTMS control point (2AD9)
