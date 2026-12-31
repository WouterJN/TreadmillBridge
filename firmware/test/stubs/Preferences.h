#pragma once
// Stand-in for the flash settings: a map in memory.
#include <map>
#include <vector>

#include "Arduino.h"

class Preferences {
 public:
  bool begin(const char* name, bool = false) {
    ns_ = std::string(name) + "/";
    return true;
  }
  void end() {}
  bool isKey(const char* k) { return data().count(ns_ + k); }
  bool remove(const char* k) { return data().erase(ns_ + k); }
  size_t putBytes(const char* k, const void* p, size_t n) {
    data()[ns_ + k].assign((const uint8_t*)p, (const uint8_t*)p + n);
    return n;
  }
  size_t getBytesLength(const char* k) { return isKey(k) ? data()[ns_ + k].size() : 0; }
  size_t getBytes(const char* k, void* p, size_t n) {
    if (!isKey(k)) return 0;
    const std::vector<uint8_t>& v = data()[ns_ + k];
    if (n > v.size()) n = v.size();
    memcpy(p, v.data(), n);
    return n;
  }
  uint8_t getUChar(const char* k, uint8_t v) { return getBytes(k, &v, sizeof(v)), v; }
  void putUChar(const char* k, uint8_t v) { putBytes(k, &v, sizeof(v)); }
  void clear() { data().clear(); }
  bool getBool(const char* k, bool v) { return getUChar(k, v); }
  void putBool(const char* k, bool v) { putUChar(k, v); }
  int32_t getInt(const char* k, int32_t v) { return getBytes(k, &v, sizeof(v)), v; }
  void putInt(const char* k, int32_t v) { putBytes(k, &v, sizeof(v)); }
  float getFloat(const char* k, float v) { return getBytes(k, &v, sizeof(v)), v; }
  void putFloat(const char* k, float v) { putBytes(k, &v, sizeof(v)); }
  String getString(const char* k, const char* v) {
    return isKey(k) ? String(std::string(data()[ns_ + k].begin(), data()[ns_ + k].end())) : String(v);
  }
  void putString(const char* k, const String& v) { putBytes(k, v.c_str(), v.length()); }
  void putDouble(const char* k, double v) { putBytes(k, &v, sizeof(v)); }
  void putUInt(const char* k, uint32_t v) { putBytes(k, &v, sizeof(v)); }
  double getDouble(const char* k, double v) { return getBytes(k, &v, sizeof(v)), v; }
  uint32_t getUInt(const char* k, uint32_t v) { return getBytes(k, &v, sizeof(v)), v; }

 private:
  static std::map<std::string, std::vector<uint8_t>>& data() {
    static std::map<std::string, std::vector<uint8_t>> m;
    return m;
  }
  std::string ns_;
};
