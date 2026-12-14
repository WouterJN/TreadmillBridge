#pragma once
#include <Arduino.h>

// Home Assistant over MQTT, with auto-discovery (device "Treadmill Bridge").
// Sensors: speed, incline, distance, time, kcal, heart rate, steps, states.
// Control goes ONLY through control.cpp, so every test-control safety limit applies:
//   arm switch (expires), speed/incline caps, max run time, overspeed stop.
//   Heartbeat: while the belt was started from HA, the bridge counts "MQTT connected and HA online"
//   as the heartbeat. If Wi-Fi, the broker or HA goes away, the belt stops after TEST_HEARTBEAT_S.
//   Stop/pause buttons always work, also for a workout started from the FitShow app.
// Disabled when MQTT_HOST is empty.

void mqttSetup();
void mqttLoop();
String mqttStateText();
void mqttRediscover();
void mqttPause(bool on);  // disconnect and stay away (an HTTPS upload needs the RAM); false: reconnect  // re-announce entities (e.g. after limits changed in the settings)
