#pragma once
#include <Arduino.h>

// Wahoo Direct Connect (DIRCON): the bridge's FTMS treadmill service over Wi-Fi (TCP port 36866, found through
// mDNS _wahoo-fitness-tnp._tcp), for Zwift, Rouvy, MyWhoosh & co. without a free Bluetooth slot. Setting "dircon"
// (off by default, restart). The data and the control point are the same as for Bluetooth apps (relay.cpp).
void dirconSetup();
void dirconLoop();
void dirconStartServices();  // network.cpp, once Wi-Fi and mDNS run
void dirconAdvertiseMdns();  // network.cpp, after restarting mDNS for a new hostname
bool dirconConnected();      // an app is connected over Wi-Fi
String dirconStateText();
// relay.cpp: a new value of an FTMS characteristic (sent to apps that subscribed to it)
void dirconNotify(uint16_t uuid16, const uint8_t* data, size_t len);
