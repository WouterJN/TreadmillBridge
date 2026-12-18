#pragma once
// Builds text (JSON mostly) in one go: every '%' in the format is replaced by the next value ("%%" = two values in a row;
// a percent sign itself is passed as a value).
//   format(sink, "\"kmh\":%,\"name\":\"%\"", {{speed, 1}, esc(name)})
// The values know their own type, so a wrong format cannot read wrong memory. Numbers look the same as with String().
#include <stddef.h>
#include <stdint.h>

#include <initializer_list>
#include <utility>

namespace bridge {

struct Arg {
  enum Kind : uint8_t { INT, UINT, FIX, STR, ESC, BOOL, NUL } kind;
  uint8_t dec = 0;
  union {
    long i;
    unsigned long u;
    double f;
    const char* s;
  };
  Arg(int v) : kind(INT), i(v) {}
  Arg(long v) : kind(INT), i(v) {}
  Arg(unsigned v) : kind(UINT), u(v) {}
  Arg(unsigned long v) : kind(UINT), u(v) {}
  Arg(bool v) : kind(BOOL), i(v) {}  // true / false
  Arg(double v, int decimals) : kind(FIX), dec((uint8_t)decimals), f(v) {}
  Arg(const char* v) : kind(STR), s(v) {}
  Arg(decltype(nullptr)) : kind(NUL), i(0) {}  // null
  template <class S, class = decltype(std::declval<const S&>().c_str())>
  Arg(const S& v) : kind(STR), s(v.c_str()) {}  // String, std::string
};

// Text from outside (names, messages): quotes and backslashes escaped, control characters left out.
inline Arg esc(const char* s) {
  Arg a(s);
  a.kind = Arg::ESC;
  return a;
}
template <class S, class = decltype(std::declval<const S&>().c_str())>
Arg esc(const S& s) { return esc(s.c_str()); }

using TextOut = void (*)(void* ctx, const char* p, size_t n);
void format(TextOut out, void* ctx, const char* fmt, std::initializer_list<Arg> args);

// Where long texts go piece by piece (a web reply, an upload), so they never need one big block of memory.
struct TextSink {
  virtual void write(const char* p, size_t n) = 0;
  void put(const char* fmt, std::initializer_list<Arg> args = {}) {
    format([](void* c, const char* p, size_t n) { ((TextSink*)c)->write(p, n); }, this, fmt, args);
  }
};

}  // namespace bridge
