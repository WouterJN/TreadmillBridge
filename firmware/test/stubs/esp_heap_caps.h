#pragma once
// Stand-in for the memory of the ESP32: always enough.
#include <stddef.h>
#define MALLOC_CAP_8BIT 0
inline size_t heap_caps_get_largest_free_block(int) { return 100000; }
inline size_t heap_caps_get_free_size(int) { return 200000; }
