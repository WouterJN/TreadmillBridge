#include "adv_build.h"

#include <string.h>

#include "ble_adv.h"

namespace bridge {

namespace {

constexpr uint16_t kFtms = 0x1826, kRsc = 0x1814;

bool put(uint8_t* to, size_t& n, const uint8_t* field, size_t len) {  // a whole field: length, type, data
  if (n + len > Advert::kMax) return false;
  memcpy(to + n, field, len);
  n += len;
  return true;
}

uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }

// Offset of the first field for which match() is true, n = none.
template <class Match>
size_t find(const uint8_t* p, size_t n, Match match) {
  for (size_t i = 0; i + 1 < n; i += 1 + p[i])
    if (p[i] && match(p[i + 1], p + i + 2, p[i] - 1u)) return i;
  return n;
}

bool isList16(uint8_t type) { return type == 0x02 || type == 0x03; }

// Is service u announced (in a list, or with data)?
bool announces(const uint8_t* p, size_t n, uint16_t u) {
  return find(p, n, [u](uint8_t type, const uint8_t* d, size_t len) {
           if (type == 0x16) return len >= 2 && le16(d) == u;
           if (!isList16(type)) return false;
           for (size_t k = 0; k + 1 < len; k += 2)
             if (le16(d + k) == u) return true;
           return false;
         }) < n;
}

// Adds service u: to the list that is there already, else in a list of its own.
bool addService(uint8_t* p, size_t& n, uint16_t u) {
  const uint8_t field[4] = {0x03, 0x03, (uint8_t)u, (uint8_t)(u >> 8)};
  const size_t at = find(p, n, [](uint8_t type, const uint8_t*, size_t) { return isList16(type); });
  if (at == n) return put(p, n, field, sizeof(field));
  if (n + 2 > Advert::kMax) return false;
  const size_t end = at + 1 + p[at];
  memmove(p + end + 2, p + end, n - end);
  memcpy(p + end, field + 2, 2);
  p[at] += 2;
  n += 2;
  return true;
}

}  // namespace

Advert buildAdvert(const uint8_t* raw, size_t len, bool footpod) {
  Advert a;
  AdvReader r(raw, len);
  AdvField f;
  while (r.next(f))
    if (!advIsName(f.type) && !put(a.main, a.mainLen, f.data - 2, f.len + 2)) break;
  const uint8_t flags[] = {0x02, 0x01, 0x06};  // can be found by everyone
  if (!a.mainLen) put(a.main, a.mainLen, flags, sizeof(flags));
  if (!announces(a.main, a.mainLen, kFtms)) {
    const uint8_t ftms[] = {0x03, 0x03, 0x26, 0x18, 0x06, 0x16, 0x26, 0x18, 0x01, 0x01, 0x00};  // with: "a treadmill"
    put(a.scan, a.scanLen, ftms, sizeof(ftms));
  }
  if (!footpod) return a;
  a.footpodInMain = announces(a.main, a.mainLen, kRsc) || addService(a.main, a.mainLen, kRsc);
  if (!a.footpodInMain) {
    const size_t at = find(a.main, a.mainLen, [](uint8_t type, const uint8_t* d, size_t n) {
      return type == 0x16 && n >= 2 && le16(d) == kFtms;
    });
    if (at < a.mainLen) {
      const size_t n = 1u + a.main[at];
      if (put(a.scan, a.scanLen, a.main + at, n)) {
        memmove(a.main + at, a.main + at + n, a.mainLen - at - n);
        a.mainLen -= n;
        a.footpodInMain = addService(a.main, a.mainLen, kRsc);
      }
    }
  }
  if (!a.footpodInMain) addService(a.scan, a.scanLen, kRsc);
  const uint8_t runningSensor[] = {0x03, 0x19, 0x40, 0x04};  // appearance 0x0440
  if (find(a.main, a.mainLen, [](uint8_t type, const uint8_t*, size_t) { return type == 0x19; }) == a.mainLen)
    put(a.main, a.mainLen, runningSensor, sizeof(runningSensor));
  return a;
}

}  // namespace bridge
