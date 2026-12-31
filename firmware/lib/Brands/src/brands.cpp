#include "brands.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <initializer_list>

// Implementation of brands.h, one section per brand in the same order. The byte layouts are documented in
// brands.h; comments here only explain what the layout does not show. Every parser checks lengths first and
// returns false on anything unexpected (fuzzed with random input).

namespace brands {

namespace {

bool startsWithNoCase(const char* s, const char* prefix) {
  if (!s) return false;
  for (; *prefix; s++, prefix++)
    if (!*s || toupper((unsigned char)*s) != toupper((unsigned char)*prefix)) return false;
  return true;
}

uint32_t be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
uint32_t le16(const uint8_t* p) { return (uint32_t)p[1] << 8 | p[0]; }
int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
bool sameReading(const Reading& a, const Reading& b) {
  return a.state == b.state && a.speed100 == b.speed100 && a.incline == b.incline && a.seconds == b.seconds &&
         a.distM == b.distM && a.kcal == b.kcal && a.steps == b.steps && a.hr == b.hr && a.maxSpeed100 == b.maxSpeed100 &&
         a.maxIncline == b.maxIncline;
}
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

}  // namespace

// ---------- PitPat ----------

namespace pitpat {

size_t statusRequest(bool framed, uint8_t counter, uint8_t* out) {
  static const uint8_t req[] = {0x6A, 0x05, 0xFD, 0xF8, 0x43};
  size_t n = 0;
  if (framed) {
    out[n++] = 0x4D;
    out[n++] = 0x00;
    out[n++] = counter;
    out[n++] = sizeof(req);
  }
  memcpy(out + n, req, sizeof(req));
  return n + sizeof(req);
}

// The offset of a complete status frame with a good checksum, or n if there is none.
static size_t findStatus(const uint8_t* d, size_t n) {
  for (size_t s = 0; s + 31 <= n; s++) {
    if (d[s] != kStart && d[s] != kStartLong && d[s] != kStartShort) continue;
    const uint8_t* p = d + s;
    size_t len = p[1];
    if (len < 31 || s + len > n || p[len - 1] != kEnd) continue;
    uint8_t x = p[1];
    for (size_t i = 2; i < len - 2; i++) x ^= p[i];
    if (x == p[len - 2]) return s;
  }
  return n;
}

bool parse(const uint8_t* d, size_t n, Reading& out, uint8_t* start) {
  const size_t s = findStatus(d, n);
  if (s >= n) return false;
  const uint8_t* p = d + s;
  const size_t len = p[1];
  if (start) *start = p[0];
  Reading r;
  r.speed100 = (uint16_t)((be16(p + 3) + 5) / 10);  // 0.001 -> 0.01 km/h
  r.distM = be32(p + 7);
  r.incline = (int8_t)(p[11] > 100 ? 0 : p[11]);
  r.hr = p[13];
  r.steps = be32(p + 14);
  if (!r.steps && p[0] == kStartLong && len >= 65) r.steps = be16(p + 43);
  r.kcal = be16(p + 18);
  uint32_t t = be32(p + 20);
  r.seconds = p[25] > 19 ? t / 1000 : t;  // milliseconds from firmware 20 on
  switch (p[26] & 0x18) {
    case 0x18: r.state = 2; break;   // starting
    case 0x08: r.state = 3; break;   // running
    case 0x10: r.state = 10; break;  // paused
    default: r.state = 0; break;     // stopped
  }
  r.maxSpeed100 = (uint16_t)((be16(p + 27) + 5) / 10);
  r.maxIncline = p[29];
  if (r.state == 0 && r.speed100) r.state = 3;
  out = r;
  return true;
}

void hideSerial(uint8_t* d, size_t n) {
  const size_t s = findStatus(d, n);
  if (s >= n) return;
  uint8_t* p = d + s;
  const size_t end = p[1] - 2u;  // the checksum
  size_t e = 32;
  while (e < end && p[e] > 0x20 && p[e] < 0x7F) e++;
  if (e < 32 + 8) return;  // no text there
  for (size_t i = 32; i < e; i++) p[i] = '*';
}

size_t command(Command cmd, uint16_t speed100, uint8_t incline, bool starting, bool framed, uint8_t counter,
               uint8_t* out) {
  size_t h = 0;
  if (framed) {
    out[h++] = 0x4D;
    out[h++] = 0x00;
    out[h++] = counter;
    out[h++] = 0x17;
  }
  uint8_t* p = out + h;
  memset(p, 0, 23);
  uint32_t sp = (uint32_t)speed100 * 10;  // 0.001 km/h
  if (sp > 65535) sp = 65535;
  p[0] = 0x6A;
  p[1] = 0x17;
  p[6] = (uint8_t)(sp >> 8);
  p[7] = (uint8_t)sp;
  p[8] = starting ? 1 : 5;  // seconds to reach the speed
  p[9] = incline;
  p[10] = 80;               // user weight, kg (only used by the pad for its calorie count)
  p[12] = cmd;              // km/h (bit 3 clear)
  static const uint8_t kUser[8] = {0x00, 0x00, 0x00, 0x0D, 0xBA, 0x9C, 0x3D, 0xEF};  // any id: the pad does not check it
  memcpy(p + 13, kUser, 8);
  uint8_t x = 0;
  for (int i = 1; i <= 20; i++) x ^= p[i];
  p[21] = x;
  p[22] = kEnd;
  return h + 23;
}

bool isName(const char* name) {
  return startsWithNoCase(name, "PITPAT") || startsWithNoCase(name, "DEERRUN") || startsWithNoCase(name, "SUPERUN");
}

}  // namespace pitpat

// ---------- Sperax ----------

namespace sperax {

uint16_t crc16(const uint8_t* d, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= d[i];
    for (int k = 0; k < 8; k++) crc = (crc & 1) ? (crc >> 1) ^ 0xA327 : crc >> 1;
  }
  return crc;
}

size_t frame(uint8_t cmd, const uint8_t* data, size_t n, uint8_t* out, size_t cap) {
  uint8_t body[64];
  if (n + 4 > sizeof(body)) return 0;
  body[0] = 0xF5;
  body[1] = (uint8_t)(n + 7);  // unstuffed length: F5 len 00 cmd data crc crc FA
  body[2] = 0x00;
  body[3] = cmd;
  if (n) memcpy(body + 4, data, n);
  uint16_t crc = crc16(body, n + 4);
  uint8_t inner[64];
  size_t in = 0;
  for (size_t i = 2; i < n + 4; i++) inner[in++] = body[i];
  inner[in++] = (uint8_t)crc;
  inner[in++] = (uint8_t)(crc >> 8);
  size_t w = 2;
  if (cap < 3) return 0;
  for (size_t i = 0; i < in; i++) {
    if (inner[i] >= 0xF0) {
      if (w + 2 >= cap) return 0;
      out[w++] = 0xF0;
      out[w++] = inner[i] & 0x0F;
    } else {
      if (w + 1 >= cap) return 0;
      out[w++] = inner[i];
    }
  }
  out[0] = 0xF5;
  out[1] = (uint8_t)(w + 1);  // the wire length: everything incl. FA
  out[w++] = 0xFA;
  return w;
}

bool Assembler::decode(const uint8_t* wire, size_t n, uint8_t& cmd, uint8_t* data, size_t cap, size_t& dn) {
  if (n < 6 || wire[0] != 0xF5 || wire[n - 1] != 0xFA) return false;
  uint8_t inner[160];
  size_t in = 0;
  for (size_t i = 2; i < n - 1;) {
    if (wire[i] == 0xF0 && i + 1 < n - 1) {
      inner[in++] = 0xF0 | wire[i + 1];
      i += 2;
    } else {
      inner[in++] = wire[i++];
    }
  }
  if (in < 4) return false;
  uint8_t chk[164];
  chk[0] = 0xF5;
  chk[1] = (uint8_t)(in + 3);
  memcpy(chk + 2, inner, in - 2);
  if (crc16(chk, in) != (uint16_t)(inner[in - 2] | inner[in - 1] << 8)) return false;
  cmd = inner[1];
  dn = in - 4;
  if (dn > cap) return false;
  memcpy(data, inner + 2, dn);
  return true;
}

bool parseTelemetry(uint8_t cmd, const uint8_t* d, size_t n, Reading& out) {
  if (cmd != 0x19 || n < 14) return false;
  Reading r;
  uint8_t st = d[2];
  r.state = st == 0x10 ? 3 : (st >= 0x11 && st <= 0x13) ? 2 : 0;
  r.seconds = be16(d + 5);
  r.distM = be16(d + 7) * 10;
  r.kcal = be16(d + 9);
  r.steps = be16(d + 11);
  r.speed100 = (uint16_t)(d[13] * 10);
  out = r;
  return true;
}

size_t speedFrame(uint16_t speed100, uint8_t* out, size_t cap) {
  uint32_t v = (speed100 + 5) / 10;
  if (v > 0xEF) v = 0xEF;
  uint8_t d[3] = {(uint8_t)(v ? 1 : 0), (uint8_t)v, 0};
  return frame(0x15, d, 3, out, cap);
}

bool isName(const char* name) {
  return startsWithNoCase(name, "SPERAX_RM01") || startsWithNoCase(name, "SPERAX_RM-01") ||
         startsWithNoCase(name, "SPERAX_RM-02");
}

}  // namespace sperax

// ---------- Domyos ----------

namespace domyos {

bool parse(const uint8_t* d, size_t n, Reading& out) {
  if (n != 26 || d[0] != 0xF0 || (d[1] != 0xBC && d[1] != 0xDB)) return false;
  Reading r;
  uint32_t inc = be16(d + 2);
  int v = inc > 10000 ? (int)inc - 65512 : (int)inc - 1000;
  r.incline = (int8_t)(v / 10);
  r.speed100 = (uint16_t)(d[7] * 10);
  r.kcal = be16(d + 10);
  r.distM = be16(d + 12) * 100;
  r.hr = d[18];
  r.state = r.speed100 ? 3 : 0;
  out = r;
  return true;
}

bool Joiner::feed(const uint8_t* d, size_t n, Reading& out) {
  if (n == 20 && d[0] == 0xF0 && (d[1] == 0xBC || d[1] == 0xDB)) {
    memcpy(part_, d, 20);
    have_ = true;
    return false;
  }
  if (have_ && (n == 6 || n == 7)) {
    have_ = false;
    uint8_t all[27];
    memcpy(all, part_, 20);
    memcpy(all + 20, d, n);
    return parse(all, 26, out);  // a 7th byte (F0 DB variant) is not used
  }
  have_ = false;
  return parse(d, n, out);
}

void speedIncline(uint16_t speed100, int incline, uint8_t* p) {
  memset(p, 0xFF, 23);
  p[0] = 0xF0;
  p[1] = 0xAD;
  uint16_t sp = (uint16_t)((speed100 + 5) / 10);
  uint16_t in = (uint16_t)((incline < 0 ? 0 : incline) * 10);
  p[4] = (uint8_t)(sp >> 8);
  p[5] = (uint8_t)sp;
  p[13] = (uint8_t)(in >> 8);
  p[14] = (uint8_t)in;
  uint8_t s = 0;
  for (int i = 0; i < 22; i++) s += p[i];
  p[22] = s;
}

namespace {
void add(Write* out, size_t max, size_t& n, const uint8_t* d, size_t len, uint16_t gap) {
  if (n >= max || len > sizeof(out[0].data)) return;
  out[n].len = (uint8_t)len;
  memcpy(out[n].data, d, len);
  out[n].gapMs = gap;
  n++;
}
// Appends the last byte: the sum of the others.
void addSum(Write* out, size_t max, size_t& n, std::initializer_list<uint8_t> b, uint16_t gap) {
  uint8_t d[24];
  size_t k = 0;
  uint8_t s = 0;
  for (uint8_t x : b) { d[k++] = x; s += x; }
  d[k++] = s;
  add(out, max, n, d, k, gap);
}
}  // namespace

size_t startSequence(uint16_t speed100, int incline, Write* out, size_t max) {
  size_t n = 0;
  // Wake-up, as the console app sends it before a start.
  addSum(out, max, n, {0xF0, 0xC8, 0x01}, 150);
  addSum(out, max, n, {0xF0, 0xC9}, 150);
  addSum(out, max, n, {0xF0, 0xA3}, 150);
  addSum(out, max, n, {0xF0, 0xA4}, 150);
  addSum(out, max, n, {0xF0, 0xA5}, 150);
  addSum(out, max, n, {0xF0, 0xAB}, 150);
  addSum(out, max, n, {0xF0, 0xC4, 0x03}, 150);
  uint8_t si[23];
  speedIncline(speed100, incline, si);
  add(out, max, n, si, 20, 0);
  add(out, max, n, si + 20, 3, 150);
  // Display / program set-up and the start itself, each with the byte sum at the end, written as 20 + rest.
  static const uint8_t kDisplay[26] = {0xF0, 0xCB, 0x02, 0x00, 0x08, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                       0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0x01, 0xFF, 0xFF, 0xFF, 0xFF};
  static const uint8_t kGo[22] = {0xF0, 0xAD, 0xFF, 0xFF, 0x00, 0x05, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                  0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x01, 0xFF, 0xFF, 0xFF};
  static const uint8_t kProgram[26] = {0xF0, 0xCB, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                       0xFF, 0x01, 0x00, 0x14, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  const struct {
    const uint8_t* m;
    size_t len;
  } msgs[] = {{kDisplay, 26}, {kGo, 22}, {kProgram, 26}};
  for (auto& x : msgs) {
    uint8_t d[27];
    memcpy(d, x.m, x.len);
    uint8_t s = 0;
    for (size_t i = 0; i < x.len; i++) s += d[i];
    d[x.len] = s;
    add(out, max, n, d, 20, 0);
    add(out, max, n, d + 20, x.len + 1 - 20, 150);
  }
  add(out, max, n, si, 20, 0);
  add(out, max, n, si + 20, 3, 150);
  return n;
}

bool isName(const char* name) {
  return startsWithNoCase(name, "DOMYOS") && !startsWithNoCase(name, "DOMYOS-BIK") &&
         !startsWithNoCase(name, "DOMYOS-ROW") && !startsWithNoCase(name, "DOMYOS-EL");
}

}  // namespace domyos

// ---------- Spirit ----------

namespace spirit {

bool isName(const char* name, Model& model) {
  if (startsWithNoCase(name, "XT385")) model = XT385;
  else if (startsWithNoCase(name, "XT485")) model = XT485;
  else if (startsWithNoCase(name, "XT800") || startsWithNoCase(name, "XT900")) model = XT_OTHER;
  else return false;
  return true;
}

bool parse(const uint8_t* d, size_t n, Reading& out) {
  if (n != 18 || d[0] != 0x5B) return false;
  Reading r;
  r.seconds = be16(d + 3);
  r.kcal = be16(d + 7) / 10;
  r.speed100 = (uint16_t)(d[10] * 10);
  r.incline = (int8_t)(d[11] / 10);
  r.state = r.speed100 ? 3 : 0;
  out = r;
  return true;
}

namespace {
size_t put(Write* out, size_t max, size_t n, std::initializer_list<uint8_t> b, uint16_t gap) {
  if (n >= max || b.size() > sizeof(out[0].data)) return n;
  size_t k = 0;
  for (uint8_t x : b) out[n].data[k++] = x;
  out[n].len = (uint8_t)k;
  out[n].gapMs = gap;
  return n + 1;
}
}  // namespace

size_t connectSequence(Model m, Write* out, size_t max) {
  // The console app's own sequences (they differ per model). XT385's ends with its start command: left out here.
  static const uint8_t k1[] = {0x5B, 0x01, 0xF0, 0x5D}, k10[] = {0x5B, 0x04, 0x00, 0x10, 0x4F, 0x4B, 0x5D},
                       k0301[] = {0x5B, 0x02, 0x03, 0x01, 0x5D}, k09[] = {0x5B, 0x04, 0x00, 0x09, 0x4F, 0x4B, 0x5D},
                       k22[] = {0x5B, 0x02, 0x22, 0x09, 0x5D}, k0202[] = {0x5B, 0x02, 0x02, 0x02, 0x5D};
  static const uint8_t a5[] = {0x5B, 0x06, 0x07, 0x01, 0x2C, 0x00, 0x61, 0x59, 0x5D}, a6[] = {0x5B, 0x03, 0x08, 0x20, 0x04, 0x5D},
                       a7[] = {0x5B, 0x05, 0x04, 0x0A, 0x00, 0x00, 0x00, 0x5D};  // XT485
  static const uint8_t b5[] = {0x5B, 0x06, 0x07, 0x00, 0x23, 0x00, 0x84, 0x40, 0x5D}, b6[] = {0x5B, 0x03, 0x08, 0x10, 0x01, 0x5D},
                       b7[] = {0x5B, 0x05, 0x04, 0x00, 0x00, 0x00, 0x00, 0x5D};  // XT800 / XT900
  static const uint8_t c5[] = {0x5B, 0x06, 0x07, 0x01, 0x23, 0x00, 0x9B, 0xAA, 0x5D},
                       c7[] = {0x5B, 0x05, 0x04, 0x62, 0x00, 0x00, 0x00, 0x5D};  // XT385 (c6 = b6)
  const uint8_t* xt485[] = {k1, k10, k0301, k0301, k10, k0301, k09, k10, k09, k09, a5, a6, a7, k22, k0202};
  const uint8_t* other[] = {k1, k10, k0301, k0301, k0301, k10, k0301, k09, k10, k09, k09, b5, b6, b7, k22, k0202};
  const uint8_t* xt385[] = {k1, k0301, k0301, k0301, k09, k09, k10, k10, k10, k10, k10, k10, k10, k10, k10, k10,
                            c5, c5, b6, c7, c7, k22, k0202};
  const uint8_t* const* seq = m == XT485 ? xt485 : m == XT385 ? xt385 : other;
  size_t count = m == XT485 ? sizeof(xt485) / sizeof(xt485[0])
                            : m == XT385 ? sizeof(xt385) / sizeof(xt385[0]) : sizeof(other) / sizeof(other[0]);
  size_t n = 0;
  for (size_t i = 0; i < count && n < max; i++) {
    out[n].len = (uint8_t)(seq[i][1] + 3);  // 5B <len> <len bytes> 5D
    memcpy(out[n].data, seq[i], out[n].len);
    out[n++].gapMs = 150;
  }
  return n;
}

size_t start(Model m, Write* out, size_t max) {
  if (m == XT_OTHER) return 0;
  uint8_t v = m == XT385 ? 0x04 : 0x03;
  size_t n = put(out, max, 0, {0x5B, 0x02, 0x03, v, 0x5D}, 200);
  return put(out, max, n, {0x5B, 0x02, 0x03, v, 0x5D}, 300);
}

size_t stop(Model m, Write* out, size_t max) {
  if (m == XT_OTHER) return 0;
  size_t n = 0;
  for (int i = 0; i < 4; i++) n = put(out, max, n, {0x5B, 0x02, 0xF1, 0x06, 0x5D}, 150);
  return n;
}

size_t speedStep(Model m, bool up, Write* out, size_t max) {
  if (m == XT385) {
    size_t n = put(out, max, 0, {0x5B, 0x02, 0xF1, (uint8_t)(up ? 0x02 : 0x03), 0x5D}, 100);
    return put(out, max, n, {0x5B, 0x04, 0x00, 0x06, 0x4F, 0x4B, 0x5D}, 400);
  }
  return put(out, max, 0, {0x5B, 0x04, 0x00, (uint8_t)(up ? 0x06 : 0x32), 0x4F, 0x4B, 0x5D}, 400);
}

size_t inclineStep(Model m, bool up, Write* out, size_t max) {
  if (m != XT385) return 0;
  size_t n = put(out, max, 0, {0x5B, 0x02, 0xF1, (uint8_t)(up ? 0x04 : 0x05), 0x5D}, 100);
  return put(out, max, n, {0x5B, 0x04, 0x00, 0x06, 0x4F, 0x4B, 0x5D}, 600);
}

}  // namespace spirit

// ---------- Nautilus / Schwinn / Bowflex ----------

namespace nautilus {

bool isName(const char* name) {
  return startsWithNoCase(name, "NAUTILUS T") || startsWithNoCase(name, "SCHWINN T") ||
         startsWithNoCase(name, "SCHWINN 570T") || startsWithNoCase(name, "BOWFLEX T");
}

bool parse(const uint8_t* d, size_t n, Reading& out) {
  Reading r;
  if (n == 12) {
    uint32_t mph100 = (uint32_t)d[3] | (uint32_t)d[4] << 8;
    r.speed100 = (uint16_t)((mph100 * 160934 + 50000) / 100000);
    r.incline = (int8_t)d[6];
  } else if (n == 17) {
    r.speed100 = (uint16_t)(d[14] * 10);
    r.kcal = be16(d + 7);
    r.incline = (int8_t)d[11];
  } else {
    return false;
  }
  r.state = r.speed100 ? 3 : 0;
  out = r;
  return true;
}

}  // namespace nautilus

namespace bowflex {

bool isName(const char* name) { return startsWithNoCase(name, "BOWFLEX T"); }

bool parse(Kind k, bool fromStatusChr, const uint8_t* d, size_t n, Reading& out) {
  if (n != (k == T8J ? 12u : 20u)) return false;
  bool anyChr = k == BTX116 || k == T8J;
  if (k == T128 && !fromStatusChr) {  // incline only
    out.incline = (int8_t)d[7];
    return true;
  }
  if (!anyChr && !fromStatusChr) return false;
  size_t sp = k == T8J ? 3 : (k == T128 || k == T6) ? 9 : 6;
  uint32_t mph100 = le16(d + sp);
  out.speed100 = (uint16_t)((mph100 * 160934 + 50000) / 100000);
  if (k == T8J) out.incline = (int8_t)d[6];
  else if (k == T216 || k == BTX116) out.incline = (int8_t)d[4];
  else if (k == T6) out.incline = 0;
  out.state = out.speed100 ? 3 : 0;
  return true;
}

size_t initSequence(Write* out, size_t max) {
  static const uint8_t m[5][7] = {{0x05, 0x01, 0xE3, 0x00, 0x17}, {0x05, 0x02, 0xE4, 0x00, 0x15},
                                  {0x05, 0x03, 0xE1, 0x00, 0x17}, {0x07, 0x04, 0xD1, 0x00, 0x1F, 0x05, 0x00},
                                  {0x05, 0x05, 0xDF, 0x00, 0x17}};
  size_t n = 0;
  for (int i = 0; i < 5 && n < max; i++, n++) {
    out[n].len = m[i][0] == 0x07 ? 7 : 5;
    memcpy(out[n].data, m[i], out[n].len);
    out[n].gapMs = 300;
  }
  return n;
}

}  // namespace bowflex

// ---------- Echelon ----------

namespace {
size_t add(Write* out, size_t max, size_t n, const uint8_t* b, size_t len, uint16_t gap) {
  if (n >= max || len > sizeof(out[0].data)) return n;
  memcpy(out[n].data, b, len);
  out[n].len = (uint8_t)len;
  out[n].gapMs = gap;
  return n + 1;
}
uint8_t sum8(const uint8_t* d, size_t n) {
  uint8_t s = 0;
  for (size_t i = 0; i < n; i++) s = (uint8_t)(s + d[i]);
  return s;
}
uint8_t xor8(const uint8_t* d, size_t n) {
  uint8_t s = 0;
  for (size_t i = 0; i < n; i++) s ^= d[i];
  return s;
}
}  // namespace

namespace echelon {

bool isName(const char* name, bool& stride4) {
  stride4 = startsWithNoCase(name, "STRIDE4");
  return startsWithNoCase(name, "ECH-STRIDE") || startsWithNoCase(name, "ECH-UK-") || startsWithNoCase(name, "ECH-FR-") ||
         startsWithNoCase(name, "ECH-SD-SPT") || startsWithNoCase(name, "STRIDE");
}

size_t connectSequence(bool stride4, Write* out, size_t max) {
  static const uint8_t a4[] = {0xF0, 0xA4, 0x00, 0x94}, a1[] = {0xF0, 0xA1, 0x00, 0x91}, a3[] = {0xF0, 0xA3, 0x00, 0x93},
                       s4[] = {0xF0, 0xE0, 0xFD, 0x3E, 0x65, 0x48, 0xD5, 0x8D};
  size_t n = 0;
  n = add(out, max, n, a4, sizeof(a4), 300);
  if (stride4) {
    n = add(out, max, n, a4, sizeof(a4), 300);
    n = add(out, max, n, s4, sizeof(s4), 300);
    n = add(out, max, n, a4, sizeof(a4), 300);
  }
  for (int i = 0; i < 4; i++) n = add(out, max, n, a1, sizeof(a1), 300);
  n = add(out, max, n, a3, sizeof(a3), 300);
  if (!stride4) n = add(out, max, n, a1, sizeof(a1), 300);
  return n;
}

size_t poll(uint8_t counter, uint8_t* o) {
  o[0] = 0xF0, o[1] = 0xA0, o[2] = 0x01, o[3] = counter, o[4] = sum8(o, 4);
  return 5;
}

size_t speed(uint16_t speed100, uint8_t* o) {
  uint16_t v = (uint16_t)(speed100 * 10u);  // 0.001 km/h
  o[0] = 0xF0, o[1] = 0xB2, o[2] = 0x02, o[3] = (uint8_t)(v >> 8), o[4] = (uint8_t)v, o[5] = sum8(o, 5);
  return 6;
}

size_t incline(int pct, uint8_t* o) {
  o[0] = 0xF0, o[1] = 0xB1, o[2] = 0x01, o[3] = (uint8_t)(pct < 0 ? 0 : pct > 15 ? 15 : pct), o[4] = sum8(o, 4);
  return 5;
}

size_t start(bool stride4, Write* out, size_t max) {
  static const uint8_t go[] = {0xF0, 0xB0, 0x01, 0x01, 0xA2}, a5[] = {0xF0, 0xA5, 0x00, 0x95},
                       d0[] = {0xF0, 0xD0, 0x01, 0x00, 0xC1}, d1[] = {0xF0, 0xD0, 0x01, 0x11, 0xD2},
                       d3[] = {0xF0, 0xD3, 0x02, 0x01, 0xF4, 0xBA};
  size_t n = 0;
  n = add(out, max, n, go, sizeof(go), 300);
  if (stride4) n = add(out, max, n, a5, sizeof(a5), 300);
  n = add(out, max, n, d0, sizeof(d0), 300);
  n = add(out, max, n, d1, sizeof(d1), 300);
  if (stride4) n = add(out, max, n, d3, sizeof(d3), 300);
  return n;
}

namespace {
// The leading decimal digits of the bytes written as hex ("4412" -> 4412, "9c01" -> 9); false if there are none.
bool decimalPrefix(std::initializer_list<uint8_t> bytes, int64_t& v) {
  v = 0;
  bool any = false;
  for (uint8_t b : bytes)
    for (int nib : {b >> 4, b & 15}) {
      if (nib > 9) return any;
      v = v * 10 + nib;
      any = true;
    }
  return any;
}
}  // namespace

bool unlockAnswer(const uint8_t* d, size_t n, uint8_t* o) {
  if (n != 8 || d[0] != 0xF0 || d[1] != 0xE0) return false;
  int64_t a, b, c;
  if (!decimalPrefix({d[4], d[2]}, a) || !decimalPrefix({d[3], d[5]}, b) || !decimalPrefix({d[6]}, c) || !c)
    return false;
  int64_t v = (a * b) % c;
  if (v < 0 || v > 99) return false;
  o[0] = 0xF0, o[1] = 0xE0, o[2] = o[3] = 0, o[4] = (uint8_t)((v / 10) << 4 | (v % 10)), o[5] = o[6] = 0;
  o[7] = sum8(o, 7);
  return true;
}

bool handle(const uint8_t* d, size_t n, bool stride4, Reading& r, uint8_t* reply, size_t& replyLen) {
  replyLen = 0;
  if (n < 2 || d[0] != 0xF0) return false;
  if (d[1] == 0xE0 && n == 8 && sum8(d, 7) == d[7]) {
    if (unlockAnswer(d, n, reply)) replyLen = 8;
    return false;
  }
  if (d[1] == 0xD0 || d[1] == 0xD2 || d[1] == 0xD3) {  // acked by sending it back
    if (n <= 24) memcpy(reply, d, n), replyLen = n;
  }
  Reading x = r;
  if (d[1] == 0xD3 && n >= 5) x.speed100 = (uint16_t)((((uint32_t)d[3] << 8 | d[4]) + 5) / 10);
  else if (d[1] == 0xD2 && n >= 4) x.incline = (int8_t)d[3];
  else if (d[1] == 0xD1 && stride4 && n >= 9) x.speed100 = (uint16_t)((uint32_t)d[7] << 8 | d[8]);
  if (d[1] == 0xD1 && n > 11 && d[11]) x.hr = d[11];
  x.state = x.speed100 ? 3 : 0;
  bool changed = x.speed100 != r.speed100 || x.incline != r.incline || x.hr != r.hr || x.state != r.state;
  r = x;
  return changed;
}

}  // namespace echelon

// ---------- Eslinker ----------

namespace eslinker {

bool isName(const char* name, bool& esang) {
  esang = startsWithNoCase(name, "ESANGLINKER");
  return esang || startsWithNoCase(name, "ESLINKER");
}

uint8_t crc8(const uint8_t* d, size_t n) {
  uint8_t c = 0;
  for (size_t i = 0; i < n; i++) {
    c ^= d[i];
    for (int k = 0; k < 8; k++) c = (uint8_t)(c & 0x80 ? (c << 1) ^ 0x07 : c << 1);
  }
  return c;
}

size_t connectSequence(bool esang, Write* out, size_t max) {
  size_t n = 0;
  if (esang) {
    // The pad's own app sequence, without the start it contains (the bridge never starts the belt by itself).
    // Between the 4th and 5th write the pad asks for the pairing answers (sent at once from handle()).
    static const uint8_t s[][7] = {{0xA9, 0xF2, 0x01, 0x2F, 0x75}, {0xA9, 0x0A, 0x01, 0xC6, 0x64},
                                   {0xA9, 0xAE, 0x01, 0xFE, 0xF8}, {0xA9, 0xA0, 0x03, 0x00, 0x00, 0x00, 0x0A},
                                   {0xA9, 0x1E, 0x01, 0xFE, 0x48}, {0xA9, 0xAE, 0x01, 0xFE, 0xF8},
                                   {0xA9, 0x8E, 0x01, 0x09, 0x2F}, {0xA9, 0xB2, 0x01, 0xFE, 0xE4},
                                   {0xA9, 0x8E, 0x01, 0x09, 0x2F}, {0xA9, 0xAE, 0x01, 0xFE, 0xF8}};
    static const uint16_t gap[] = {300, 300, 300, 7000, 300, 2000, 300, 3000, 300, 300};
    for (size_t i = 0; i < 10; i++) n = add(out, max, n, s[i], s[i][2] + 4, gap[i]);
    return n;
  }
  // Other Eslinker pads: the app's sequence without its speed command.
  static const uint8_t t[][9] = {{0x08, 0x01, 0x86},
                                 {0xA9, 0x08, 0x01, 0x86, 0x26},
                                 {0xA9, 0x80, 0x05, 0x05, 0xB0, 0x04, 0x52, 0xA9, 0x66},
                                 {0xA9, 0x08, 0x04, 0xB2, 0x51, 0x03, 0x52, 0x17},
                                 {0xA9, 0x1E, 0x01, 0xFE, 0x48},
                                 {0xA9, 0x0A, 0x01, 0x01, 0xA3},
                                 {0xA9, 0xF0, 0x01, 0x01, 0x59},
                                 {0xA9, 0xA0, 0x03, 0xFF, 0x00, 0x00, 0xF5},
                                 {0xA9, 0xA0, 0x03, 0x00, 0x00, 0x00, 0x0A},
                                 {0xA9, 0xF0, 0x01, 0x01, 0x59},
                                 {0xA9, 0xA0, 0x03, 0x00, 0x00, 0x00, 0x0A},
                                 {0xA9, 0xA0, 0x03, 0x01, 0x00, 0x00, 0x0B},
                                 {0xA9, 0xA0, 0x03, 0x01, 0x00, 0x00, 0x0B}};
  static const uint8_t len[] = {3, 5, 9, 8, 5, 5, 5, 7, 7, 5, 7, 7, 7};
  for (size_t i = 0; i < 13; i++) n = add(out, max, n, t[i], len[i], 300);
  return n;
}

size_t speed(uint16_t speed100, uint8_t* o) {
  uint32_t mph10 = (uint32_t)(speed100 * 0.0621371 + 0.5);  // km/h x100 -> 0.1 mph (rounded)
  o[0] = 0xA9, o[1] = 0x01, o[2] = 0x01, o[3] = (uint8_t)(mph10 > 255 ? 255 : mph10), o[4] = xor8(o, 4);
  return 5;
}

size_t handshakeAnswer(uint8_t r, uint8_t* o) {
  o[0] = 0xA9, o[1] = 0x08, o[2] = 0x01, o[3] = r, o[4] = crc8(o + 3, 1);
  return 5;
}

size_t pairAnswer(uint8_t x, uint8_t r1, uint8_t r2, uint8_t* o) {
  uint8_t s = (uint8_t)(r1 + r2), p = (uint8_t)(r1 * r2);
  const uint8_t orders[6][4] = {{r1, r2, s, p}, {r1, r2, p, s}, {s, r1, r2, p},
                                {p, r1, r2, s}, {s, p, r1, r2}, {p, s, r1, r2}};
  o[0] = 0xA9, o[1] = 0x08, o[2] = 0x04;
  memcpy(o + 3, orders[x % 6], 4);
  o[7] = crc8(o + 3, 4);
  return 8;
}

int handle(const uint8_t* d, size_t n, bool esang, Reading& r, uint8_t& x) {
  if (n < 2 || d[0] != 0xA9) return 0;
  if (esang) {
    if (n >= 5 && d[1] == 0x08 && d[2] == 0x01 && d[3] == 0xFF && d[4] == 0x5F) return 2;
    if (n >= 4 && d[1] == 0x08 && d[2] == 0x04) return x = d[3], 3;
    if (n == 5 && d[1] == 0xE0) {
      r.speed100 = (uint16_t)(d[3] * 16.0934 + 0.5);  // 0.1 mph -> km/h x100
      r.incline = 0;
      r.state = r.speed100 ? 3 : 0;
      return 1;
    }
    return 0;
  }
  if (n == 17) {
    r.speed100 = (uint16_t)(d[14] * 10);
    r.incline = (int8_t)d[11];
    r.kcal = be16(d + 7);
    r.state = r.speed100 ? 3 : 0;
    return 1;
  }
  return 0;
}

}  // namespace eslinker

// ---------- Sperax P3 Max ----------

namespace sperax {

bool isP3Name(const char* name) { return startsWithNoCase(name, "SPERAX_P3"); }

bool parseP3(uint8_t cmd, const uint8_t* d, size_t n, Reading& out) {
  if (cmd != 0x19 || n < 17) return false;
  Reading r;
  uint8_t st = d[2];
  r.state = st == 0x10 ? 3 : st == 0x0F ? 4 : 0;
  r.seconds = le16(d + 6);
  r.distM = le16(d + 8) * 10;
  r.steps = d[12];
  r.speed100 = (uint16_t)(d[13] * 10);
  r.incline = (int8_t)(d[14] > 10 ? 10 : d[14]);
  r.maxSpeed100 = 1200;
  r.maxIncline = 10;
  out = r;
  return true;
}

size_t runFrame(uint8_t state, uint16_t speed100, int incline, uint8_t* out, size_t cap) {
  uint32_t v = (speed100 + 5) / 10;
  if (v > 120) v = 120;
  uint8_t d[3] = {state, (uint8_t)(state == 0x01 ? v : 0), (uint8_t)clampInt(incline, 0, 10)};
  return frame(0x15, d, 3, out, cap);
}

}  // namespace sperax

// ---------- Merach ----------

namespace merach {

size_t frame(const uint8_t* payload, size_t n, uint8_t* out, size_t cap) {
  if (n + 3 > cap) return 0;
  uint8_t x = 0;
  out[0] = 0x02;
  for (size_t i = 0; i < n; i++) out[1 + i] = payload[i], x ^= payload[i];
  out[n + 1] = x;
  out[n + 2] = 0x03;
  return n + 3;
}

size_t speedIncline(uint16_t speed100, int incline, uint8_t* out7) {
  int mph10 = (int)lroundf(speed100 / 16.09344f);  // km/h x100 -> mph x10
  if (speed100 > 0) mph10 = clampInt(mph10, 6, 40);
  const uint8_t p[4] = {0x53, 0x02, (uint8_t)mph10, (uint8_t)clampInt(incline, 0, 12)};
  return frame(p, 4, out7, 7);
}

}  // namespace merach

// ---------- RZ_TreadMil ----------

namespace rz {

bool isName(const char* name) { return startsWithNoCase(name, "RZ_TREADMIL"); }

size_t command(uint8_t group, uint8_t type, const uint8_t* data, size_t n, uint8_t* out, size_t cap) {
  if (n + 7 > cap) return 0;
  size_t w = 0;
  out[w++] = 0xFB;
  out[w++] = (uint8_t)(3 + n);
  out[w++] = group;
  out[w++] = type;
  out[w++] = 0x01;  // "master": without it the treadmill ignores stop and speed
  for (size_t i = 0; i < n; i++) out[w++] = data[i];
  uint8_t sum = 0;
  for (size_t i = 1; i < w; i++) sum += out[i];
  out[w++] = sum;
  out[w++] = 0xFC;
  return w;
}

size_t start(uint8_t* out, size_t cap) { return command(0xA2, 0x01, nullptr, 0, out, cap); }
size_t stop(uint8_t* out, size_t cap) { return command(0xA2, 0x04, nullptr, 0, out, cap); }

size_t speedIncline(uint16_t speed100, int incline, uint8_t* out, size_t cap) {
  // Out-of-range values are ignored by the treadmill without an error: keep them inside 1.0-22.0 km/h, 0-22.
  const uint8_t d[4] = {(uint8_t)clampInt((speed100 + 5) / 10, 10, 220), (uint8_t)clampInt(incline, 0, 22), 0, 0};
  return command(0xA1, 0x02, d, 4, out, cap);
}

bool parse(const uint8_t* d, size_t n, Reading& out) {
  if (n < 7 || d[0] != 0xFD || d[n - 1] != 0xFE || d[1] != n - 2 || d[2] != 0xA1) return false;
  uint8_t sum = 0;
  for (size_t i = 1; i < n - 2; i++) sum += d[i];
  if (sum != d[n - 2]) return false;
  static const uint8_t kState[] = {0, 2, 3, 0, 4, 0};  // idle, starting, running, -, stopping, stopped
  Reading r;
  r.state = d[3] < sizeof(kState) ? kState[d[3]] : 0;
  r.maxSpeed100 = 2200;
  r.maxIncline = 22;
  if (n == 18 && d[3] != 0) {  // with state 0 a full frame carries the console's set-up targets, not counters
    r.speed100 = (uint16_t)(d[5] * 10);
    r.incline = (int8_t)(d[6] > 22 ? 22 : d[6]);
    r.seconds = (uint32_t)d[8] * 3600 + d[9] * 60 + d[10];
    r.distM = be16(d + 11) * 10;
    r.kcal = be16(d + 13) / 10;
    r.hr = d[15];
  } else if (n != 7 && n != 18) {
    return false;
  }
  out = r;
  return true;
}

}  // namespace rz

// ---------- FITIME / GFit ----------

namespace fitime {

size_t controller(uint8_t cmd, uint8_t a, uint8_t b, uint8_t* out7) {
  out7[0] = cmd;
  out7[1] = a;
  out7[2] = b;
  out7[3] = 0;
  out7[4] = 0;
  out7[5] = (uint8_t)(((cmd + a) ^ b) + 37);
  out7[6] = (uint8_t)(((cmd ^ a) + b) + 2);
  return 7;
}

bool parseGfit(const uint8_t* d, size_t n, Reading& out) {
  if (n != 12) return false;
  uint8_t x[12];
  for (size_t i = 0; i < 12; i++) x[i] = (uint8_t)(((uint8_t)(d[i] - 37) ^ 2) - 38);
  Reading r;
  r.speed100 = (uint16_t)(x[1] * 10);
  r.seconds = be16(x + 2);
  r.distM = be16(x + 4) * 10;
  r.kcal = be16(x + 6);
  r.hr = x[8];
  r.incline = (int8_t)(x[9] > 40 ? 40 : x[9]);
  r.state = r.speed100 ? 3 : 0;
  out = r;
  return true;
}

bool isHnkName(const char* name) { return startsWithNoCase(name, "LJJ-SPORTS"); }

size_t hnkSpeed(uint16_t speed100, int incline, uint8_t* out9) {
  uint8_t sp = (uint8_t)clampInt((speed100 + 5) / 10, 0, 200), inc = (uint8_t)clampInt(incline, 0, 40);
  const uint8_t f[9] = {0xFA, 0xEF, 0x11, 0x00, inc, 0x00, sp, 0x11, (uint8_t)(inc + 17 + sp + 17)};
  memcpy(out9, f, 9);
  return 9;
}

bool parseHnk(const uint8_t* d, size_t n, Reading& r) {
  if (n < 4 || d[0] != 0xFA || d[1] != 0xEF) return false;
  Reading o = r;
  switch (d[2]) {
    case 0x91:
      if (n > 6) r.state = d[6] == 0xF3 ? 3 : 0;
      break;
    case 0x92:
      if (n > 6) {
        r.incline = (int8_t)(d[4] > 40 ? 40 : d[4]);
        r.speed100 = (uint16_t)(d[6] * 10);
      }
      break;
    case 0x95:
      if (n > 8) {
        r.seconds = be16(d + 3);
        r.distM = be16(d + 5) * 10;
        r.kcal = d[8];
      }
      break;
    default:
      return false;
  }
  return !sameReading(o, r);
}

}  // namespace fitime

// ---------- Sole / Dyaco ----------

namespace sole {

bool isName(const char* name) {
  if (!name) return false;
  static const char* const kPrefix[] = {"F63", "F65", "F80", "F85", "F89", "S77", "TT8", "ST90", "TRX7.5"};
  for (const char* p : kPrefix)
    if (startsWithNoCase(name, p)) return true;
  static const char* const kExact[] = {"SPIRIT BT", "XTERRA BT", "SOLE BT", "FUEL BT", "TR3.0", "TR6.45",
                                       "TR6.65", "CT900", "F950L-PRO", "FT500", "FT520", "T3"};
  for (const char* e : kExact)
    if (startsWithNoCase(name, e) && strlen(name) == strlen(e)) return true;
  return false;
}

size_t frame(const uint8_t* data, size_t n, uint8_t* out, size_t cap) {
  if (n + 3 > cap || n > 250) return 0;
  out[0] = 0x5B;
  out[1] = (uint8_t)n;
  if (n) memcpy(out + 2, data, n);
  out[n + 2] = 0x5D;
  return n + 3;
}

namespace {
uint32_t toKmh100(uint8_t v10, bool imperial) {  // speed x10 in the console's units -> km/h x100
  return imperial ? (uint32_t)lroundf(v10 * 16.09344f) : (uint32_t)v10 * 10;
}
}  // namespace

int handle(const uint8_t* d, size_t n, Reading& r, Info& info, uint8_t* reply, size_t& replyLen) {
  replyLen = 0;
  if (n < 4 || d[0] != 0x5B || d[n - 1] != 0x5D || d[1] != n - 3) return 0;
  const uint8_t* m = d + 2;  // the message: type + data
  size_t mn = n - 3;
  uint8_t type = m[0];
  if (type == 0x00 || type == 0x02) return 0;  // an ack, or the echo of our own start
  if (type == 0xF0) {
    if (mn < 7) return 0;
    info.have = true;
    info.model = m[1];
    info.imperial = m[3] == 1;
    info.maxSpeed10 = m[4];
    info.maxIncline = m[6];
    return 2;
  }
  if (type == 0x03) {  // workout mode: echoed back (5 bytes; anything far longer is not a mode message)
    if (n > 16) return 0;
    memcpy(reply, d, n);
    replyLen = n;
  } else {
    const uint8_t ack[] = {0x5B, 0x04, 0x00, type, 0x4F, 0x4B, 0x5D};
    memcpy(reply, ack, sizeof(ack));
    replyLen = sizeof(ack);
  }
  Reading o = r;
  switch (type) {
    case 0x03:
      if (mn >= 2) {
        info.mode = m[1];
        r.state = m[1] == 0x04 ? 3 : m[1] == 0x02 ? 2 : m[1] == 0x06 ? 10 : 0;
        if (r.state != 3) r.speed100 = 0;
      }
      break;
    case 0x06:
      if (mn >= 10) {
        r.seconds = (uint32_t)m[1] * 60 + m[2];
        uint32_t dist = be16(m + 3);  // x100 km or miles
        r.distM = info.imperial ? (uint32_t)lroundf(dist * 16.09344f) : dist * 10;
        r.kcal = be16(m + 5);
        r.hr = m[7];
        r.speed100 = (uint16_t)toKmh100(m[8], info.imperial);
        r.incline = (int8_t)m[9];
        if (!info.mode) r.state = r.speed100 ? 3 : 0;
      }
      break;
    case 0x11:
      if (mn >= 2) r.speed100 = (uint16_t)toKmh100(m[1], info.imperial);
      break;
    case 0x12:
      if (mn >= 2) r.incline = (int8_t)m[1];
      break;
    default:
      break;
  }
  if (info.have && info.maxSpeed10) {
    r.maxSpeed100 = (uint16_t)toKmh100(info.maxSpeed10, info.imperial);
    r.maxIncline = info.maxIncline;
  }
  return sameReading(o, r) ? 0 : 1;
}

size_t startSequence(Write* out, size_t max) {
  static const uint8_t kSeq[][9] = {
      {0x5B, 0x06, 0x07, 0x01, 0x23, 0x00, 0x9B, 0x43, 0x5D},  // user profile (a neutral default)
      {0x5B, 0x03, 0x08, 0x10, 0x01, 0x5D},                    // program: manual
      {0x5B, 0x05, 0x04, 0x00, 0x00, 0x00, 0x00, 0x5D},        // no target
      {0x5B, 0x02, 0x02, 0x02, 0x5D},                          // workout mode: start
  };
  static const uint8_t kLen[] = {9, 6, 8, 5};
  size_t k = 0;
  for (size_t i = 0; i < 4 && k < max; i++, k++) {
    out[k].len = kLen[i];
    memcpy(out[k].data, kSeq[i], kLen[i]);
    out[k].gapMs = 500;  // it cannot take messages quickly
  }
  return k;
}

size_t step(bool up, uint8_t* out5) {
  const uint8_t f[5] = {0x5B, 0x02, 0xF1, (uint8_t)(up ? 0x02 : 0x03), 0x5D};
  memcpy(out5, f, 5);
  return 5;
}

}  // namespace sole

// ---------- KingSmith 0x1234 ----------

namespace ks1234 {

namespace {
const char* const kAlphabet[kTables] = {
    "SaCw4FGHIJqLhN+P9RVTU/WcY6ObDdefgEijklmnopQrsBuvMxXz1yA2t5078KZ3",
    "ZaCw4FGHIJqLhN+P9RMTU/WcY6ObDdefgEijklmnopQrsBuvVxXz1yA2t5078KS3",
    "0aCw4FGHIJqLhN+P9RVTU/WcY6ObDdefgEijklmnopQrsBuvMxXz1yA2t5Z78KS3",
    "ZaCw4FGHIJqLhN9P+RVTU/WcY6ObDdefgEijklmnopQrsBuvMxXz1yA2t5078KS3",
    "iaCw4FGHIJqLhN+P9RVTU/WcY6ObDdefgEZjklmnopQrsBuvMxXz1yA2t5078KS3",
    "ZaCw4FGHIJqLhN+P8RVTU/WcY6ObDdefgEijklmnopQrsBuvMxXz1yA2t5079KS3",
    "baCw4FGHIJqLhN+P9RVTU/WcY6OZDdefgEijklmnopQrsBuvMxXz1yA2t5078KS3",
};
int indexOf(char c, int table) {
  if (table < 0 || table >= kTables) table = 0;
  const char* p = strchr(kAlphabet[table], c);
  return c && p ? (int)(p - kAlphabet[table]) : -1;
}
bool knownLine(const char* l) {
  static const char* const kWords[] = {"props ", "servers ", "shake", "version", "time_posix", "get_pk", "pk ", "ok", "error"};
  for (const char* c = l; *c; c++)  // plain command text only: a wrong alphabet gives stray bytes
    if (!isalnum((unsigned char)*c) && !strchr(" ._-:,", *c)) return false;
  for (const char* w : kWords)
    if (!strncmp(l, w, strlen(w))) return true;
  return false;
}
}  // namespace

bool isName(const char* name, int& table) {
  table = 0;
  if (!name) return false;
  if (startsWithNoCase(name, "KS-NACH-MXG")) return table = 6, true;
  if (startsWithNoCase(name, "KS-NGCH-G1C")) return table = 5, true;
  static const char* const kPrefix[] = {"KS-ST-K12PRO", "KS-R1AC", "KS-HC-R1AA", "KS-HC-R1AC", "KS-X21",
                                        "KS-HDSC-X21C", "KS-HDSY-X21C", "KS-NACH-X21C", "KS-NGCH-X21C"};
  for (const char* p : kPrefix)
    if (startsWithNoCase(name, p)) return true;
  return false;
}

bool Lines::decodeAny(char* out, size_t cap) {
  if (decode(buf_, len_, out, cap, table_) && knownLine(out)) return true;
  for (int t = 0; t < kTables; t++)
    if (t != table_ && decode(buf_, len_, out, cap, t) && knownLine(out)) {
      table_ = t;
      return true;
    }
  return decode(buf_, len_, out, cap, table_);  // unknown words, but text: passed on
}

size_t encode(const char* text, uint8_t* out, size_t cap, int table) {
  size_t n = strlen(text), w = 0;
  if ((n + 2) / 3 * 4 + 1 > cap) return 0;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)(uint8_t)text[i] << 16;
    if (i + 1 < n) v |= (uint32_t)(uint8_t)text[i + 1] << 8;
    if (i + 2 < n) v |= (uint8_t)text[i + 2];
    const char* a = kAlphabet[table >= 0 && table < kTables ? table : 0];
    out[w++] = (uint8_t)a[(v >> 18) & 63];
    out[w++] = (uint8_t)a[(v >> 12) & 63];
    out[w++] = i + 1 < n ? (uint8_t)a[(v >> 6) & 63] : '=';
    out[w++] = i + 2 < n ? (uint8_t)a[v & 63] : '=';
  }
  out[w++] = '\r';
  return w;
}

bool Lines::isText(uint8_t b) { return b == '=' || indexOf((char)b, 0) >= 0; }  // every alphabet: the same letters

bool Lines::decode(const char* in, size_t n, char* out, size_t cap, int table) {
  uint32_t v = 0;
  int bits = 0;
  size_t w = 0;
  for (size_t i = 0; i < n; i++) {
    if (in[i] == '=') break;
    int k = indexOf(in[i], table);
    if (k < 0) return false;
    v = v << 6 | (uint32_t)k;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (w + 1 >= cap) return false;
      char c = (char)((v >> bits) & 0xFF);
      if ((uint8_t)c < 0x20 && c != '\t') return false;  // not a text line
      out[w++] = c;
    }
  }
  out[w] = 0;
  return w > 0;
}

bool parseProps(const char* line, Reading& r, State& st) {
  if (strncmp(line, "props ", 6) != 0) return false;
  char key[40], val[40];
  const char* p = line + 6;
  while (*p) {
    while (*p == ' ') p++;
    int used = 0;
    const char* tok = p;
    if (sscanf(p, "%39s %39s%n", key, val, &used) != 2 || used <= 0) break;
    p += used;
    if (!strcmp(key, "runState")) r.state = atoi(val) == 1 ? 3 : 0;
    else if (!strcmp(key, "CurrentSpeed")) r.speed100 = (uint16_t)clampInt((int)lroundf((float)atof(val) * 100), 0, 3000);
    else if (!strcmp(key, "RunningTotalTime")) r.seconds = (uint32_t)strtoul(val, nullptr, 10);
    else if (!strcmp(key, "RunningSteps")) r.steps = (uint32_t)strtoul(val, nullptr, 10);
    else if (!strcmp(key, "RunningDistance")) r.distM = (uint32_t)strtoul(val, nullptr, 10);
    else if (!strcmp(key, "BurnCalories")) r.kcal = (uint32_t)strtoul(val, nullptr, 10) / 1000;
    else if (!strcmp(key, "ControlMode")) st.controlMode = atoi(val);
    else if (!strcmp(key, "ErrorCode")) st.error = atoi(val);
    else if (!strcmp(key, "Max")) {
      st.maxKmh = (float)atof(val);
      if (st.maxKmh > 0 && st.maxKmh < 30) r.maxSpeed100 = (uint16_t)lroundf(st.maxKmh * 100);
    } else if (!strcmp(key, "Error")) {  // "props Error ErrorCode -5000": its "value" is the next key
      p = tok + 5;
    }
  }
  return true;
}

}  // namespace ks1234

// ---------- True / Assault / WdWay ----------

namespace truetm {

bool isName(const char* name, Kind& kind) {
  if (!name) return false;
  if (startsWithNoCase(name, "ASSAULT TREADMILL ")) return kind = ASSAULT, true;
  if (startsWithNoCase(name, "WDWAY") && strlen(name) == 8) return kind = WDWAY, true;
  if (!startsWithNoCase(name, "TRUE")) return false;
  // "TRUE TREADMILL 123", "TRUE ELLIPTICAL 123" and "TRUE 1000" are other (FTMS) modules
  for (const char* p : {"TRUE TREADMILL ", "TRUE ELLIPTICAL "}) {
    size_t k = strlen(p);
    if (startsWithNoCase(name, p) && strlen(name) >= k + 3) {
      bool digits = true;
      for (const char* c = name + k; *c; c++) digits &= isdigit((unsigned char)*c) != 0;
      if (digits) return false;
    }
  }
  if (startsWithNoCase(name, "TRUE 1000")) return false;
  kind = TRUE_;
  return true;
}

bool parse(const uint8_t* d, size_t n, Kind kind, Reading& r) {
  auto spd = [&](size_t i) { r.speed100 = (uint16_t)le16(d + i); r.state = r.speed100 ? 3 : 0; };
  switch (kind) {
    case WDWAY:
      if (n != 18) return false;
      spd(6);
      r.incline = (int8_t)((d[16] + 5) / 10);
      return true;
    case ASSAULT:
      if (n != 16) return false;
      spd(5);
      return true;
    default:
      if (n == 16) spd(6), r.incline = (int8_t)((d[14] + 5) / 10);
      else if (n == 19) spd(7);
      else if (n == 4) r.incline = (int8_t)((d[2] + 5) / 10);
      else return false;
      return true;
  }
}

}  // namespace truetm

// ---------- LifeSpan ----------

namespace lifespan {

bool isName(const char* name) { return startsWithNoCase(name, "LIFESPAN"); }

size_t query(Query q, uint8_t* out5) {
  const uint8_t f[5] = {0xA1, (uint8_t)q, 0, 0, 0};
  memcpy(out5, f, 5);
  return 5;
}

size_t speed(uint16_t speed100, uint8_t* out5) {
  const uint8_t f[5] = {0xD0, (uint8_t)(speed100 / 100), (uint8_t)(speed100 % 100), 0, 0};
  memcpy(out5, f, 5);
  return 5;
}

size_t connectSequence(Write* out, size_t max) {
  static const uint8_t kSeq[][5] = {{0x02, 0, 0, 0, 0}, {0xC2, 0, 0, 0, 0}, {0xE9, 0xFF, 0, 0, 0}, {0xE4, 0x00, 0xF4, 0, 0}};
  size_t k = 0;
  for (; k < 4 && k < max; k++) {
    out[k].len = 5;
    memcpy(out[k].data, kSeq[k], 5);
    out[k].gapMs = 300;  // one answer per request
  }
  return k;
}

bool parse(const uint8_t* d, size_t n, Query last, Reading& r) {
  if (n < 4 || d[0] != 0xA1) return false;
  switch (last) {
    case Q_SPEED:
      if (d[3] > 99) return false;
      r.speed100 = (uint16_t)(d[2] * 100 + d[3]);
      r.state = r.speed100 ? 3 : 0;
      return true;
    case Q_DIST:
      r.distM = d[2] * 1000u + d[3] * 10u;
      return true;
    case Q_KCAL:
      r.kcal = be16(d + 2);
      return true;
    case Q_STEPS:
      r.steps = be16(d + 2);
      return true;
    case Q_TIME:
      if (n < 5) return false;
      r.seconds = d[2] * 3600u + d[3] * 60u + d[4];
      return true;
    default:
      return false;
  }
}

}  // namespace lifespan

// ---------- Focus ----------

namespace focus {

bool isName(const char* name) { return startsWithNoCase(name, "EW-TM-") || startsWithNoCase(name, "E450"); }

size_t frame(uint8_t cmd, const uint8_t* data, size_t n, uint8_t* out, size_t cap) {
  if (n + 4 > cap || n > 250) return 0;
  out[0] = 0xF0;
  out[1] = cmd;
  out[2] = (uint8_t)n;
  if (n) memcpy(out + 3, data, n);
  uint8_t sum = 0;
  for (size_t i = 0; i < n + 3; i++) sum += out[i];
  out[n + 3] = sum;
  return n + 4;
}

size_t control(uint8_t op, uint16_t speed100, int incline, uint8_t* out7) {
  const uint8_t d[3] = {op, (uint8_t)clampInt((speed100 + 5) / 10, 0, 220), (uint8_t)clampInt(incline, 0, 15)};
  return frame(0xC3, d, 3, out7, 7);
}

size_t connectSequence(Write* out, size_t max) {
  static const uint8_t z10[10] = {};
  static const uint8_t c1[] = {0x00, 0x00}, c4[] = {0x00, 0x3A, 0x01, 0xAF, 0x4D}, c6[] = {0x01};
  struct Step { uint8_t cmd; const uint8_t* d; uint8_t n; };
  const Step steps[] = {{0xC0, nullptr, 0}, {0xC1, c1, 2}, {0xC3, z10, 3}, {0xC5, z10, 10}, {0xC4, c4, 5},
                        {0xC3, z10, 3}, {0xC6, c6, 1}, {0xC3, z10, 3}};
  size_t k = 0;
  for (const Step& st : steps) {
    if (k >= max) break;
    out[k].len = (uint8_t)frame(st.cmd, st.d, st.n, out[k].data, sizeof(out[k].data));
    out[k].gapMs = 300;
    k++;
  }
  return k;
}

bool parse(const uint8_t* d, size_t n, Reading& r) {
  if (n != 20) return false;
  r.speed100 = (uint16_t)(d[10] * 10);
  r.incline = (int8_t)(d[11] > 15 ? 15 : d[11]);
  r.state = r.speed100 ? 3 : 0;
  return true;
}

}  // namespace focus

// ---------- Pafers ----------

namespace pafers {

bool isName(const char* name) { return startsWithNoCase(name, "PAFERS_"); }

size_t speed(uint16_t speed100, uint8_t* out5) {
  const uint8_t f[5] = {0x55, 0x0F, 0x02, (uint8_t)(speed100 / 100), (uint8_t)(speed100 % 100)};
  memcpy(out5, f, 5);
  return 5;
}

size_t incline(int inc, uint8_t* out4) {
  const uint8_t f[4] = {0x55, 0x11, 0x01, (uint8_t)clampInt(inc, 0, 15)};
  memcpy(out4, f, 4);
  return 4;
}

size_t connectSequence(Write* out, size_t max) {
  static const uint8_t s9[] = {0x55, 0x08, 0x01, 0x01}, s1[] = {0x55, 0xBB, 0x01, 0xFF}, s2[] = {0x55, 0x0C, 0x01, 0xFF},
                       s3[] = {0x55, 0x1F, 0x01, 0xFF}, s5[] = {0x55, 0x01, 0x06, 0x39, 0x01, 0x32, 0x19, 0xA5, 0x32},
                       s6[] = {0x55, 0x15, 0x01, 0x00}, s7b[] = {0x55, 0x0F, 0x02, 0x00, 0x0A},
                       s7[] = {0x55, 0x0F, 0x02, 0x01, 0x00}, s8[] = {0x55, 0x11, 0x01, 0x00};
  struct Step { const uint8_t* d; uint8_t n; };
  // the stop (0A 01 02) its own app sends while connecting is left out: the bridge never moves the belt by itself
  const Step steps[] = {{s9, 4}, {s1, 4}, {s2, 4}, {s3, 4}, {kKeepAlive, 13}, {s5, 9},
                        {s6, 4}, {s7b, 5}, {s7, 5}, {s8, 4}, {s9, 4}};
  size_t k = 0;
  for (const Step& st : steps) {
    if (k >= max) break;
    out[k].len = st.n;
    memcpy(out[k].data, st.d, st.n);
    out[k].gapMs = 300;
    k++;
  }
  return k;
}

bool parse(const uint8_t* d, size_t n, Reading& r) {
  if (n == 4 && d[0] == 0x55 && d[1] == 0x09 && d[2] == 0x01) {
    if (d[3] == 0) r.state = 0, r.speed100 = 0;
    return true;
  }
  if (n != 13 || d[10] > 99) return false;
  r.speed100 = (uint16_t)(d[9] * 100 + d[10]);
  r.incline = (int8_t)(d[11] > 15 ? 15 : d[11]);
  r.state = r.speed100 > 100 ? 3 : 0;  // it reports 1 km/h also when the belt stands still
  return true;
}

}  // namespace pafers

// ---------- Wahoo KICKR RUN ----------

namespace kickrun {

bool isName(const char* name) { return startsWithNoCase(name, "KICKR RUN"); }

size_t speed(uint16_t speed100, bool first, uint8_t* out6) {
  uint32_t ums = (uint32_t)lroundf(speed100 * (1e6f / 360.0f));  // km/h x100 -> um/s
  const uint8_t f[6] = {0x02, (uint8_t)ums, (uint8_t)(ums >> 8), (uint8_t)(ums >> 16), 0x00,
                        (uint8_t)(first ? 0xFF : 0x0A)};
  memcpy(out6, f, 6);
  return 6;
}

int handle(const uint8_t* d, size_t n, uint8_t* reply, size_t& replyLen) {
  replyLen = 0;
  if (n >= 7 && d[0] == 0xFE && d[1] == 0x86 && d[2] == 0x01) {
    reply[0] = 0x87;
    memcpy(reply + 1, d + 3, 4);
    replyLen = 5;
    return 3;
  }
  if (n >= 5 && d[0] == 0xFD && d[1] == 0xE0 && d[2] == 0x01) {
    reply[0] = 0xE0;
    reply[1] = d[3];
    reply[2] = d[4];
    replyLen = 3;
    return 1;
  }
  if (n >= 3 && d[0] == 0xFD && d[1] == 0xE0 && d[2] == 0x02) return 2;
  return 0;
}

}  // namespace kickrun

// ---------- Octane Zero Runner ----------

namespace octane {

bool isName(const char* name) { return startsWithNoCase(name, "ZR7") || startsWithNoCase(name, "ZR8"); }

bool parseFrame(const uint8_t* f, size_t n, Reading& r) {
  if (n < 4 || f[0] != 0xA5 || n != (size_t)f[1] + 2 || f[n - 2] != 0x01) return false;
  uint8_t sum = 0;
  for (size_t i = 2; i < n; i++) sum += f[i];
  if (sum) return false;
  int cadence = -1, pace = -1;
  for (size_t pos = 2; pos < n - 2;) {
    size_t width = 0;
    switch (f[pos]) {
      case 0x06: width = 8; break;
      case 0x03: width = 1; break;
      case 0x3A: case 0x23: case 0x24: case 0x0B: case 0x0D: case 0xDF: width = 2; break;
      case 0x0E: width = 6; break;
      case 0x39: case 0x20: width = 4; break;
      default: break;
    }
    if (!width || pos + 1 + width > n - 2) break;  // an unknown field: its length is unknown too
    if (f[pos] == 0x3A) cadence = (int)le16(f + pos + 1);
    if (f[pos] == 0x23) pace = (int)le16(f + pos + 1);
    pos += 1 + width;
  }
  if (cadence == 0) {
    r.speed100 = 0;
    r.state = 0;
  } else if (pace > 0) {
    uint32_t sp = (uint32_t)(360000u / (uint32_t)pace);  // s/km -> km/h x100
    r.speed100 = (uint16_t)(sp > 3000 ? 3000 : sp);
    r.state = r.speed100 > 100 ? 3 : 0;
  } else {
    return false;
  }
  return true;
}

bool Assembler::feed(const uint8_t* d, size_t n, Reading& r) {
  if (n && d[0] == 0xA5 && (!len_ || n >= 2)) len_ = 0;  // a new frame (re-sync after a lost piece)
  if (!len_ && (!n || d[0] != 0xA5)) return false;
  if (len_ + n > sizeof(buf_)) {
    len_ = 0;
    return false;
  }
  memcpy(buf_ + len_, d, n);
  len_ += n;
  if (len_ < 2) return false;
  size_t want = (size_t)buf_[1] + 2;
  if (len_ < want) return false;
  bool ok = parseFrame(buf_, want, r);
  len_ = 0;
  return ok;
}

}  // namespace octane

// ---------- iFit Wi-Fi consoles ----------

namespace ifit {

namespace {
// The value of "key" (as a string "1.5" or a number 1.5); a key must be followed by ':'.
bool num(const char* j, size_t n, const char* key, float& out) {
  size_t kl = strlen(key);
  for (size_t i = 0; i + kl + 2 < n; i++) {
    if (j[i] != '"' || memcmp(j + i + 1, key, kl) != 0 || j[i + 1 + kl] != '"') continue;
    size_t p = i + kl + 2;
    while (p < n && (j[p] == ' ' || j[p] == ':')) p++;
    if (p < n && j[p] == '"') p++;
    char buf[16];
    size_t b = 0;
    while (p < n && b < sizeof(buf) - 1 && ((j[p] >= '0' && j[p] <= '9') || j[p] == '.' || j[p] == '-' || j[p] == ','))
      buf[b++] = j[p] == ',' && p + 1 < n && j[p + 1] >= '0' && j[p + 1] <= '9' ? '.' : j[p], p++;
    if (b && buf[b - 1] == ',') b--;
    buf[b] = 0;
    if (!b) return false;
    char* end = nullptr;
    float v = strtof(buf, &end);
    if (end == buf || v != v || v < -1000 || v > 100000) return false;
    out = v;
    return true;
  }
  return false;
}
}  // namespace

bool parse(const char* j, size_t n, Values& o) {
  Values v;
  float x;
  if (num(j, n, "Current KPH", x) || num(j, n, "KPH", x)) v.hasSpeed = true, v.kph = x < 0.1f ? 0 : x;
  else if (num(j, n, "MPH", x)) v.hasSpeed = true, v.kph = x < 0.06f ? 0 : x * 1.609344f;
  if (num(j, n, "Actual Incline", x) || num(j, n, "Incline", x)) v.hasIncline = true, v.incline = x;
  if (num(j, n, "Kilometers", x) || num(j, n, "Chilometri", x)) v.hasKm = true, v.km = x;
  if (num(j, n, "Chest Pulse", x) && x > 0 && x < 250) v.hasHr = true, v.hr = (uint8_t)x;
  if (num(j, n, "Maximum KPH", x) && x > 1 && x < 30) v.hasMaxKph = true, v.maxKph = x;
  if (num(j, n, "Maximum Incline", x) && x >= 0 && x <= 40) v.hasMaxIncline = true, v.maxIncline = x;
  if (!(v.hasSpeed || v.hasIncline || v.hasKm || v.hasHr || v.hasMaxKph || v.hasMaxIncline)) return false;
  o = v;
  return true;
}

size_t setSpeed(float kph, char* out, size_t cap) {
  int t = (int)(kph * 10 + 0.5f);
  int r = snprintf(out, cap, "{\"type\":\"set\",\"values\":{\"KPH\":\"%d.%d\"}}", t / 10, t % 10);
  return r > 0 && (size_t)r < cap ? (size_t)r : 0;
}

size_t setIncline(float pct, char* out, size_t cap) {
  int h = (int)(pct * 2 + (pct < 0 ? -0.5f : 0.5f));  // half percent steps
  int a = h < 0 ? -h : h;
  int r = snprintf(out, cap, "{\"type\":\"set\",\"values\":{\"Incline\":\"%s%d.%d\"}}", h < 0 ? "-" : "", a / 2,
                   a % 2 ? 5 : 0);
  return r > 0 && (size_t)r < cap ? (size_t)r : 0;
}

}  // namespace ifit

// ---------- foot sensors (RSC) ----------

namespace rsc {

bool parse(const uint8_t* d, size_t n, Data& out) {
  if (n < 4) return false;
  Data r;
  uint8_t fl = d[0];
  r.speed100 = (uint16_t)(((uint32_t)le16(d + 1) * 360u + 128u) / 256u);  // 1/256 m/s -> km/h x100
  r.cadence = d[3];
  r.running = (fl & 0x04) != 0;
  size_t i = 4;
  if (fl & 0x01) {
    if (n < i + 2) return false;
    r.hasStride = true;
    r.strideCm = (uint16_t)le16(d + i);
    i += 2;
  }
  if (fl & 0x02) {
    if (n < i + 4) return false;
    r.hasDistance = true;
    r.distDm = (uint32_t)d[i] | (uint32_t)d[i + 1] << 8 | (uint32_t)d[i + 2] << 16 | (uint32_t)d[i + 3] << 24;
  }
  out = r;
  return true;
}

bool parsePower(const uint8_t* d, size_t n, int16_t& watts) {
  if (n < 4) return false;
  watts = (int16_t)le16(d + 2);
  return watts >= 0 && watts < 3000;
}

}  // namespace rsc

const char* unsupportedBrand(const char* name) {
  static const struct {
    const char* prefix;
    const char* brand;
  } k[] = {
      {"I_TL", "NordicTrack / ProForm (iFit)"}, {"I_IT", "NordicTrack / ProForm (iFit)"},

  };
  for (auto& e : k)
    if (startsWithNoCase(name, e.prefix)) return e.brand;
  return nullptr;
}

}  // namespace brands
