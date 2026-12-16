#include "log.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdarg.h>

// Ring buffer of the last kLines lines (fixed size: no heap use, ~24 kB). Lines longer than kLineLen are cut.
static constexpr size_t kLines = 150;
static constexpr size_t kLineLen = 160;

static char gLines[kLines][kLineLen];
static size_t gNext = 0;   // slot for the next line
static size_t gCount = 0;  // lines in the buffer (up to kLines)
static uint32_t gSeq = 0;  // number of lines ever logged
static SemaphoreHandle_t gMutex = nullptr;

void logInit() { gMutex = xSemaphoreCreateMutex(); }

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
  strlcpy(gLines[gNext], line, kLineLen);
  gNext = (gNext + 1) % kLines;
  if (gCount < kLines) gCount++;
  gSeq++;
  xSemaphoreGive(gMutex);
}

String logDump() {
  String out;
  if (!gMutex) return out;
  out.reserve(gCount * 60);
  xSemaphoreTake(gMutex, portMAX_DELAY);
  size_t start = (gNext + kLines - gCount) % kLines;
  for (size_t i = 0; i < gCount; i++) {
    out += gLines[(start + i) % kLines];
    out += '\n';
  }
  xSemaphoreGive(gMutex);
  return out;
}

// Lines with sequence number >= since (what the page has not seen yet); next = the number to ask for next time.
// If since is older than the buffer, it starts at the oldest line still there. At most about kChunk bytes at a time
// (the rest follows with the next call): the whole buffer at once does not always fit in the free memory.
String logSince(uint32_t since, uint32_t& next) {
  String out;
  if (!gMutex) return out;
  xSemaphoreTake(gMutex, portMAX_DELAY);
  uint32_t oldest = gSeq - gCount;
  if (since < oldest) since = oldest;
  constexpr size_t kChunk = 3000;
  size_t bytes = 0;
  uint32_t end = since;
  while (end < gSeq && bytes < kChunk) bytes += strlen(gLines[end++ % kLines]) + 1;
  if (out.reserve(bytes)) {
    for (uint32_t seq = since; seq < end; seq++) {
      out += gLines[seq % kLines];
      out += '\n';
    }
    next = end;
  } else {
    next = since;  // no memory now: try again later
  }
  xSemaphoreGive(gMutex);
  return out;
}
