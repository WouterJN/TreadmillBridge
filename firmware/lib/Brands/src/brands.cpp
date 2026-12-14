#include "brands.h"

#include <ctype.h>
#include <string.h>

#include <initializer_list>

namespace brands {

namespace {

bool startsWithNoCase(const char* s, const char* prefix) {
  if (!s) return false;
  for (; *prefix; s++, prefix++)
    if (!*s || toupper((unsigned char)*s) != toupper((unsigned char)*prefix)) return false;
  return true;
}

uint32_t be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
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

bool parse(const uint8_t* d, size_t n, Reading& out) {
  for (size_t s = 0; s + 31 <= n; s++) {
    if (d[s] != kStart) continue;
    const uint8_t* p = d + s;
    size_t len = p[1];
    if (len < 31 || s + len > n || p[len - 1] != kEnd) continue;
    uint8_t x = p[1];
    for (size_t i = 2; i < len - 2; i++) x ^= p[i];
    if (x != p[len - 2]) continue;
    Reading r;
    r.speed100 = (uint16_t)((be16(p + 3) + 5) / 10);  // 0.001 -> 0.01 km/h
    r.distM = be32(p + 7);
    r.incline = (int8_t)(p[11] > 100 ? 0 : p[11]);
    r.hr = p[13];
    r.steps = be32(p + 14);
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
  return false;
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
  memcpy(body + 4, data, n);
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

const char* unsupportedBrand(const char* name) {
  static const struct {
    const char* prefix;
    const char* brand;
  } k[] = {
      {"I_TL", "NordicTrack / ProForm (iFit)"}, {"I_IT", "NordicTrack / ProForm (iFit)"},
      {"KS-NACH-MXG", "KingSmith R2"},  {"KS-NGCH-G1C", "KingSmith R2"},
  };
  for (auto& e : k)
    if (startsWithNoCase(name, e.prefix)) return e.brand;
  return nullptr;
}

}  // namespace brands
