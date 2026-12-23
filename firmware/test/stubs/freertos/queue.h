#pragma once
// Stand-in for the FreeRTOS queue.
#include <stdint.h>
#include <string.h>

#include <deque>
#include <vector>

struct StandInQueue {
  std::deque<std::vector<uint8_t>> items;
  size_t size, max;
};
typedef StandInQueue* QueueHandle_t;
#define pdTRUE 1
inline QueueHandle_t xQueueCreate(int n, size_t size) {
  static std::deque<StandInQueue> all;
  all.push_back(StandInQueue{{}, size, (size_t)n});
  return &all.back();
}
inline int xQueueSend(QueueHandle_t q, const void* p, int) {
  if (q->items.size() >= q->max) return 0;
  q->items.emplace_back((const uint8_t*)p, (const uint8_t*)p + q->size);
  return 1;
}
inline int xQueuePeek(QueueHandle_t q, void* p, int) {
  if (q->items.empty()) return 0;
  memcpy(p, q->items.front().data(), q->size);
  return 1;
}
inline int xQueueReceive(QueueHandle_t q, void* p, int) {
  if (!xQueuePeek(q, p, 0)) return 0;
  q->items.pop_front();
  return 1;
}
