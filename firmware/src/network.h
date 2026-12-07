#pragma once
#include <Arduino.h>

// Wi-Fi, mDNS (treadmill-bridge.local), OTA updates and the web pages:
//   /          status (auto-refresh)
//   /log       log of everything the bridge sees
//   /services  GATT dump of the treadmill
//   /send?hex= send a READ command (payload only, framing is added)
//   /update    upload new firmware.bin (login admin / OTA_PASSWORD)
void networkSetup();
void networkLoop();
String networkWifiJson();  // Wi-Fi + hotspot state
