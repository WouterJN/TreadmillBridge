#pragma once
// Stand-in for the flash file system: there is none (workouts then keep no track).
#include "Arduino.h"

struct File {
  operator bool() const { return false; }
  size_t write(const uint8_t*, size_t) { return 0; }
  size_t print(const char*) { return 0; }
  void close() {}
};
struct NoFileSystem {
  bool begin(bool) { return false; }
  bool exists(const char*) { return false; }
  bool exists(const String&) { return false; }
  bool mkdir(const char*) { return false; }
  bool remove(const String&) { return false; }
  File open(const String&, const char*) { return File(); }
  size_t totalBytes() { return 1; }
  size_t usedBytes() { return 0; }
};
static NoFileSystem LittleFS;
using std::max;
using std::min;
inline int constrain(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
