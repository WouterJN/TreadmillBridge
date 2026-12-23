#pragma once
#include <Arduino.h>

class NimBLEAdvertisedDevice;

// Optional Bluetooth heart-rate strap / watch broadcasting the standard Heart Rate service (0x180D).
// The bridge connects to it as a second client. Its heart rate then goes to Home Assistant, the web page and
// the stats. On/off + address in the web settings (off by default).
void hrLoop();
void hrNoteAdvert(const NimBLEAdvertisedDevice* dev);  // from the scan callback
bool hrConnecting();                                    // an attempt is running (only one at a time can)
bool hrConnected();                                     // a strap is connected (uses a Bluetooth slot)
bool hrBpm(uint8_t& bpm);                                // fresh (< 5 s) heart rate from the strap
String hrStateText();
String hrCandidatesJson();
void hrScanNow();  // search 10 s (for the picker)
