#pragma once
#include <Arduino.h>

// Home Assistant over MQTT, with auto-discovery (device "Treadmill Bridge").
// Sensors: speed, incline, distance, time, kcal, heart rate, steps, states.
// Control goes ONLY through control.cpp, so the same safety rules apply as on the web page:
//   optional arming (setting require_arm), speed/incline limits, max run time, overspeed stop.
//   Heartbeat: while the belt was started from HA, the bridge counts "MQTT connected and HA online"
//   as the heartbeat. With auto-stop on, the belt stops heartbeat_s after Wi-Fi, the broker or HA went away.
//   Stop/pause buttons always work, also for a workout started from an app or the console.
// Disabled when MQTT_HOST is empty.

void mqttSetup();
uint16_t mqttUnreachableInARow();  // connects in a row that found no broker (0 after a connect or a refused login)
void mqttLoop();
String mqttStateText();
void mqttRediscover();    // re-announce entities (e.g. after limits changed in the settings)
void mqttPause(bool on);  // disconnect and stay away (an HTTPS upload needs the RAM); false: reconnect
