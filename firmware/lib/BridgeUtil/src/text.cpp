#include "text.h"

#include <math.h>
#include <string.h>

namespace bridge {

namespace {

size_t digits(unsigned long v, char* end) {  // written backwards, up to `end`
  char* p = end;
  do *--p = (char)('0' + v % 10);
  while (v /= 10);
  return (size_t)(end - p);
}

// Fixed number of decimals; the same rounding as the Arduino core, so the numbers on the page stay as they were.
size_t fixed(double v, unsigned dec, char* b, size_t cap) {
  if (isnan(v)) return memcpy(b, "nan", 3), 3;
  size_t n = 0;
  if (v < 0.0) b[n++] = '-', v = -v;
  double round = 2.0;
  for (unsigned i = 0; i < dec; i++) round *= 10.0;
  v += 1.0 / round;
  if (isinf(v) || v >= 1e15) return memcpy(b + n, "inf", 3), n + 3;
  double pow = 1.0;
  unsigned count = 1;
  while (v >= 10.0 * pow) pow *= 10.0, count++;
  v /= pow;
  for (count += dec; count-- > 0 && n + 2 < cap;) {
    int d = (int)v;
    if (d > 9) d = 9;
    b[n++] = (char)('0' + d);
    if (count == dec && dec) b[n++] = '.';
    v = (v - d) * 10.0;
  }
  return n;
}

}  // namespace

void format(TextOut out, void* ctx, const char* fmt, std::initializer_list<Arg> args) {
  const Arg* a = args.begin();
  for (const char* p = fmt;;) {
    const char* q = strchr(p, '%');
    size_t n = q ? (size_t)(q - p) : strlen(p);
    if (n) out(ctx, p, n);
    if (!q) return;
    p = q + 1;
    if (a == args.end()) continue;  // fewer values than places: left empty
    char b[40];
    switch (a->kind) {
      case Arg::INT: {
        bool neg = a->i < 0;
        size_t k = digits(neg ? 0UL - (unsigned long)a->i : (unsigned long)a->i, b + sizeof(b));
        if (neg) b[sizeof(b) - ++k] = '-';
        out(ctx, b + sizeof(b) - k, k);
        break;
      }
      case Arg::UINT: {
        size_t k = digits(a->u, b + sizeof(b));
        out(ctx, b + sizeof(b) - k, k);
        break;
      }
      case Arg::FIX: out(ctx, b, fixed(a->f, a->dec, b, sizeof(b))); break;
      case Arg::BOOL: a->i ? out(ctx, "true", 4) : out(ctx, "false", 5); break;
      case Arg::NUL: out(ctx, "null", 4); break;
      case Arg::STR:
        if (a->s && *a->s) out(ctx, a->s, strlen(a->s));
        break;
      case Arg::ESC: {
        const char* s = a->s ? a->s : "";
        while (*s) {  // runs of normal characters in one go
          const char* e = s;
          while ((uint8_t)*e >= 0x20 && *e != '"' && *e != '\\') e++;
          if (e != s) out(ctx, s, (size_t)(e - s));
          if (!*e) break;
          if ((uint8_t)*e >= 0x20) {
            const char two[2] = {'\\', *e};
            out(ctx, two, 2);
          }
          s = e + 1;
        }
        break;
      }
    }
    a++;
  }
}

}  // namespace bridge
