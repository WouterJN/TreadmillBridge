#pragma once
#include <Arduino.h>

class NimBLEAdvertisedDevice;

// Optional foot sensor (Stryd, Zwift RunPod, Polar Stride, … : Running Speed and Cadence 0x1814, Stryd also
// Cycling Power 0x1818) next to the treadmill: cadence, stride and measured running power for the web page,
// Home Assistant and apps (power replaces the estimate). Like the heart-rate strap it is a second Bluetooth
// client and takes one of the 3 Bluetooth connections. On/off + address in the web settings (off by default).
// (A foot sensor can also BE the treadmill, for one without Bluetooth: picked in the treadmill picker.)
void podLoop();
void podNoteAdvert(const NimBLEAdvertisedDevice* dev);  // from the scan callback
bool podConnecting();                                    // an attempt is running (only one at a time can)
bool podConnected();
bool podCadence(uint8_t& spm);                           // fresh (< 5 s) values only
bool podPower(int16_t& watts);
bool podStride(uint16_t& cm);
String podStateText();
String podCandidatesJson();
void podScanNow();
