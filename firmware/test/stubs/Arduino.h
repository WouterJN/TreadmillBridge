#pragma once
// Stand-in for the Arduino core: a String and a clock that the test moves on (gNow).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <string>
#include <functional>
#include <initializer_list>
#include <algorithm>
extern uint32_t gNow;
inline uint32_t millis() { return gNow; }
class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  String(const std::string& c) : s(c) {}
  explicit String(int v) : s(std::to_string(v)) {}
  explicit String(unsigned v) : s(std::to_string(v)) {}
  explicit String(long v) : s(std::to_string(v)) {}
  explicit String(unsigned long v) : s(std::to_string(v)) {}
  explicit String(double v, int d = 2) { char b[40]; snprintf(b, sizeof b, "%.*f", d, v); s = b; }
  const char* c_str() const { return s.c_str(); }
  size_t length() const { return s.size(); }
  bool concat(const char* p, size_t n) { s.append(p, n); return true; }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(const char* o) { s += o; return *this; }
  String& operator+=(char o) { s += o; return *this; }
  bool operator==(const char* o) const { return s == o; }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator!=(const String& o) const { return s != o.s; }
  float toFloat() const { return (float)atof(s.c_str()); }
  double toDouble() const { return atof(s.c_str()); }
  String substring(size_t a, size_t b = std::string::npos) const { return a >= s.size() ? String() : String(s.substr(a, b == std::string::npos ? b : b - a)); }
  bool startsWith(const char* p) const { return s.rfind(p, 0) == 0; }
  bool endsWith(const char* p) const { size_t n = strlen(p); return s.size() >= n && !s.compare(s.size() - n, n, p); }
  void remove(size_t i) { s.erase(i); }
  void trim() {
    s.erase(0, s.find_first_not_of(" \t\r\n"));
    s.erase(s.find_last_not_of(" \t\r\n") + 1);
  }
  void toLowerCase() { for (char& c : s) c = (char)tolower((unsigned char)c); }
  std::string::const_iterator begin() const { return s.begin(); }
  std::string::const_iterator end() const { return s.end(); }
  bool isEmpty() const { return s.empty(); }
  bool reserve(size_t n) { s.reserve(n); return true; }
  int indexOf(char c, size_t from) const { auto i = s.find(c, from); return i == std::string::npos ? -1 : (int)i; }
  int indexOf(const char* p) const { auto i = s.find(p); return i == std::string::npos ? -1 : (int)i; }
  char operator[](size_t i) const { return s[i]; }
  long toInt() const { return atol(s.c_str()); }
};
struct EspStandIn {
  uint64_t getEfuseMac() { return 1; }
  uint32_t getMaxAllocHeap() { return 100000; }
};
static EspStandIn ESP;
inline String operator+(const String& a, const String& b) { return String(a.s + b.s); }
inline String operator+(const String& a, const char* b) { return String(a.s + b); }
inline String operator+(const String& a, char b) { return String(a.s + b); }
inline String operator+(const String& a, size_t b) { return String(a.s + std::to_string(b)); }
inline String operator+(const char* a, const String& b) { return String(std::string(a) + b.s); }
