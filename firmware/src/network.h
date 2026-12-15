#pragma once
#include <Arduino.h>

// Wi-Fi (station, setup hotspot, roaming), mDNS (treadmill-bridge.local), OTA (PlatformIO and /update upload),
// the dashboard (web/index.html) and the JSON API (/api/...). The full route list is in startServices().
// Everything needs the admin login except STOP / pause / disarm and the first-start setup.
void networkSetup();
void networkLoop();
String networkWifiJson();  // Wi-Fi + hotspot state
