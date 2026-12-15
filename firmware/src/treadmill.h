#pragma once
#include <Arduino.h>

#include "fitshow.h"
#include "ftms.h"

// Treadmill side (BLE client, or the iFit Wi-Fi console): find the treadmill, connect, and read it.
// Protocols: FitShow (FFF0/FFE0/AE00, polled every second), FTMS (0x1826, notifications), WalkingPad (FE00) and the
// own-protocol brands of lib/Brands. Whatever the treadmill speaks, its status ends up as one FitShow status
// (treadmillLastStatus), which statistics, Home Assistant, the web page and the FTMS translation for apps read.
// Choice: the address picked in the settings, else automatically the best treadmill seen (the one from before,
// else the strongest). See the overview at the top of treadmill.cpp.
// Belt control is only reachable through control.cpp (safety limits, STOP always, heartbeat auto-stop).

// Where a treadmill notification came from (treadmill.cpp queues them, relayFromTreadmill gets the first five).
enum TreadmillSource : uint8_t {
  SRC_FITSHOW, SRC_FTMS_DATA, SRC_FTMS_MACHINE, SRC_FTMS_TRAINING, SRC_FTMS_CONTROL, SRC_WALKINGPAD, SRC_BRAND,
  SRC_BRAND_MAIN  // a brand's main status characteristic (Bowflex)
};

void treadmillSetup();
void treadmillLoop();

// Frames and sends a payload (e.g. {0x50, 0x02}). Only read-only commands
// are accepted. Returns false if not connected or refused.
bool treadmillSendPayload(const uint8_t* payload, size_t len, String& error);

String treadmillStateText();   // "scanning", "connected to FS-xxxx (aa:bb..)"
String treadmillServices();    // GATT dump made at connect time
bool treadmillLastStatus(fitshow::Status& out, uint32_t& ageMs);
bool treadmillLastFtms(ftms::TreadmillData& out, uint32_t& ageMs);  // standard FTMS data

// ---- Low-level control. ONLY for control.cpp, which enforces the safety limits. ----
bool treadmillConnected();
// No new Bluetooth scans (treadmill search, heart-rate strap) while on: frees RAM for an HTTPS connection.
void bleScansPause(bool on);
bool bleScansPaused();
bool treadmillHasFitshow();
bool treadmillHasFtmsControl();
bool treadmillHasFtms();  // treadmill offers FTMS (0x1826) itself
bool treadmillIsWalkingPad();  // KingSmith WalkingPad (own protocol, translated to/from FitShow)
const char* treadmillBrand();  // own-protocol brand ("PitPat", "Sperax", "Domyos"; translated like the WalkingPad), or ""
bool treadmillFitshowControl(const uint8_t* payload, size_t len);  // no read-only check
bool treadmillFtmsControl(const uint8_t* data, size_t len);        // writes the FTMS control point
bool treadmillFtmsLastResponse(uint8_t& op, uint8_t& result, uint32_t& ageMs);

// ---- Setup helpers ----
String treadmillCandidatesJson();                          // FitShow/FTMS devices seen while scanning

// ---- Treadmill report (to add support for an unknown treadmill) ----
String treadmillReport();       // plain text: state, services, last data, nearby devices (addresses half masked)
String treadmillNearbyJson();   // all devices seen while scanning + state of the "look inside" check
bool treadmillInspect(const String& address, String& error);  // connect to one device, list services, listen 6 s
bool treadmillRange(float& maxSpeedKmh, int& maxIncline);
bool treadmillFtmsStatus(String& machine, String& training);  // last FTMS status events  // the treadmill's own maximums (FTMS), if known

// ---- Relay: raw writes from the FitShow app (relay.cpp), unchanged ----
bool treadmillRelayWriteFitshow(const uint8_t* data, size_t len);
bool treadmillRelayWriteFtmsCp(const uint8_t* data, size_t len);
