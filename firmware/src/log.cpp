#include "log.h"

#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdarg.h>

#include "line_ring.h"

// The last lines, about 100 of normal length, in a fixed block (no heap use). Lines longer than kLineLen are cut.
static constexpr size_t kLineLen = 160;
static bridge::LineRing<6144> gRing;
static SemaphoreHandle_t gMutex = nullptr;

void logInit() {
  gRing.startAt(0x10000 + (esp_random() & 0x3FFFFFFF));
  gMutex = xSemaphoreCreateMutex();
}

// printf-style; prefixed with the uptime ("  123.456 ..."). Safe from any task (the BLE task logs too).
void logf(const char* fmt, ...) {
  char msg[kLineLen - 12];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);

  char line[kLineLen];
  unsigned long ms = millis();
  snprintf(line, sizeof(line), "%6lu.%03lu %s", ms / 1000, ms % 1000, msg);
  Serial.println(line);

  if (!gMutex) return;
  xSemaphoreTake(gMutex, portMAX_DELAY);
  gRing.add(line);
  xSemaphoreGive(gMutex);
}

// Lines with sequence number >= since (what the page has not seen yet); next = the number to ask for next time.
// If since is older than the buffer, it starts at the oldest line still there. At most about 3 kB at a time (the rest
// follows with the next call): the whole buffer at once does not always fit in the free memory.
String logSince(uint32_t since, uint32_t& next) {
  String out;
  if (!gMutex) return out;
  xSemaphoreTake(gMutex, portMAX_DELAY);
  next = gRing.read(since, 3000, [&](size_t n) { return (bool)out.reserve(n); }, [&](char c) { out += c; });
  xSemaphoreGive(gMutex);
  return out;
}
