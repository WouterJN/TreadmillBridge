#pragma once
#include <Arduino.h>

// Logs to USB serial and to a ring buffer shown at http://<bridge>/log,
// so you can follow the bridge without a cable. Thread-safe.
void logInit();
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
String logDump();  // oldest first
String logSince(uint32_t since, uint32_t& next);  // lines with seq >= since; next = seq for the next call
