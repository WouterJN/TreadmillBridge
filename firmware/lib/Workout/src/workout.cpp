#include "workout.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace workout {

bool (*roomFor)(size_t bytes) = nullptr;

namespace {

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (unsigned char)s[a] <= ' ') a++;
  while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
  return s.substr(a, b - a);
}

void cutName(std::string& s) {  // at most 60 bytes, never halfway a letter (UTF-8)
  if (s.size() <= 60) return;
  size_t n = 60;
  while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
  s.resize(n);
}

std::string lower(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> w;
  std::string cur;
  for (char c : s) {
    if ((unsigned char)c <= ' ' || c == ',') {
      if (!cur.empty()) w.push_back(cur), cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) w.push_back(cur);
  return w;
}

bool number(const std::string& s, float& v) {
  if (s.empty()) return false;
  char* end = nullptr;
  v = strtof(s.c_str(), &end);
  return end && *end == 0 && isfinite(v);
}

// "5:00", "1:02:30", "90s", "5min", "400m", "1.5km"
bool length(const std::string& t, uint32_t& durS, uint32_t& distM) {
  durS = distM = 0;
  std::string s = lower(t);
  float v;
  if (s.find(':') != std::string::npos) {
    uint32_t total = 0;
    size_t start = 0;
    int parts = 0;
    while (true) {
      size_t c = s.find(':', start);
      std::string p = s.substr(start, c == std::string::npos ? std::string::npos : c - start);
      if (p.empty() || p.find_first_not_of("0123456789") != std::string::npos) return false;
      total = total * 60 + (uint32_t)atoi(p.c_str());
      if (++parts > 3) return false;
      if (c == std::string::npos) break;
      start = c + 1;
    }
    durS = total;
    return durS > 0;
  }
  auto ends = [&](const char* suf, float mul, bool dist) {
    size_t n = strlen(suf);
    if (s.size() <= n || s.compare(s.size() - n, n, suf) != 0) return false;
    if (!number(s.substr(0, s.size() - n), v) || v <= 0) return false;
    if (dist) distM = (uint32_t)(v * mul + 0.5f);
    else durS = (uint32_t)(v * mul + 0.5f);
    return true;
  };
  if (ends("km", 1000, true) || ends("min", 60, false) || ends("m", 1, true) || ends("s", 1, false) ||
      ends("h", 3600, false))
    return durS > 0 || distM > 0;
  return false;
}

// "6", "6.5", "6-9" (ramp), "-" (keep). Units ("km/h", "%") are stripped by the caller.
bool range(const std::string& s, float& a, float& b) {
  if (s == "-") { a = b = kKeep; return true; }
  size_t d = s.find('-', 1);
  if (d == std::string::npos) {
    if (!number(s, a) || a < 0) return false;
    b = a;
    return true;
  }
  return number(s.substr(0, d), a) && number(s.substr(d + 1), b) && a >= 0 && b >= 0;
}

std::string stripUnit(std::string s) {
  s = lower(s);
  for (const char* u : {"km/h", "kmh", "%"}) {
    size_t n = strlen(u);
    if (s.size() > n && s.compare(s.size() - n, n, u) == 0) s.erase(s.size() - n);
  }
  return s;
}

void totals(Program& p) {
  p.totalS = p.totalM = 0;
  for (auto& s : p.steps) p.totalS += s.durS, p.totalM += s.distM;
}

// Attribute value of one XML tag ("" if missing).
std::string attr(const std::string& tag, const char* name) {
  std::string key = lower(name);
  std::string t = lower(tag);
  size_t pos = 0;
  while ((pos = t.find(key, pos)) != std::string::npos) {
    bool startOk = pos > 0 && (t[pos - 1] == ' ' || t[pos - 1] == '\t' || t[pos - 1] == '\n' || t[pos - 1] == '\r');
    size_t e = pos + key.size();
    while (e < t.size() && t[e] == ' ') e++;
    if (startOk && e < t.size() && t[e] == '=') {
      e++;
      while (e < t.size() && t[e] == ' ') e++;
      if (e < t.size() && (t[e] == '"' || t[e] == '\'')) {
        char q = t[e];
        size_t end = t.find(q, e + 1);
        if (end == std::string::npos) return "";
        return tag.substr(e + 1, end - e - 1);
      }
    }
    pos += key.size();
  }
  return "";
}

float attrF(const std::string& tag, const char* name, float def) {
  float v;
  return number(trim(attr(tag, name)), v) ? v : def;
}

// Calls f(name, tag text) for every opening tag (<name ...> or <name .../>).
template <typename F>
void eachTag(const std::string& xml, F f) {
  size_t pos = 0;
  while ((pos = xml.find('<', pos)) != std::string::npos) {
    size_t end = xml.find('>', pos);
    if (end == std::string::npos) return;
    if (xml[pos + 1] != '/' && xml[pos + 1] != '?' && xml[pos + 1] != '!') {
      size_t n = pos + 1;
      while (n < end && xml[n] != ' ' && xml[n] != '/' && xml[n] != '\t' && xml[n] != '\n' && xml[n] != '\r') n++;
      f(lower(xml.substr(pos + 1, n - pos - 1)), xml.substr(pos, end - pos + 1), end);
    }
    pos = end + 1;
  }
}

// Where needle (lower case) is in s from `from` on, upper or lower case in s. npos when it is not there.
size_t findNoCase(const std::string& s, const std::string& needle, size_t from) {
  if (needle.empty() || s.size() < needle.size()) return std::string::npos;
  for (size_t i = from; i + needle.size() <= s.size(); i++) {
    size_t k = 0;
    while (k < needle.size() && (char)tolower((unsigned char)s[i + k]) == needle[k]) k++;
    if (k == needle.size()) return i;
  }
  return std::string::npos;
}

// The text of <name>…</name> (name in lower case), without a lower-case copy of the whole file.
std::string elementText(const std::string& xml, const char* name) {
  std::string open = std::string("<") + name + ">", close = std::string("</") + name + ">";
  size_t a = findNoCase(xml, open, 0);
  if (a == std::string::npos) return "";
  a += open.size();
  size_t b = findNoCase(xml, close, a);
  if (b == std::string::npos) return "";
  return trim(xml.substr(a, b - a));
}

bool add(Program& p, const Step& s, std::string& error) {
  std::vector<Step>& v = p.steps;
  if (v.size() >= kMaxSteps) {
    error = "too many steps (max " + std::to_string(kMaxSteps) + ")";
    return false;
  }
  if (v.size() == v.capacity()) {  // grows by half, never past kMaxSteps (doubling would ask for 1024 steps at once)
    size_t want = v.size() + v.size() / 2;
    want = want < 16 ? 16 : want > kMaxSteps ? kMaxSteps : want;
    if (roomFor && !roomFor(want * sizeof(Step))) {
      error = "not enough memory for so many steps";
      return false;
    }
    v.reserve(want);
  }
  v.push_back(s);
  return true;
}

}  // namespace

bool parseText(const std::string& text, Program& out, std::string& error) {
  out = Program();
  // The steps in one block from the start, as many as there are lines (only repeats make more; then add() grows the
  // list). Growing step by step leaves the old blocks behind as holes, and a long program would then no longer find a
  // block big enough in a small memory.
  size_t lines = 1;
  for (char c : text) lines += c == '\n';
  if (lines > kMaxSteps) lines = kMaxSteps;
  if (lines > 16 && (!roomFor || roomFor(lines * sizeof(Step)))) out.steps.reserve(lines);
  struct Frame { size_t start; int times; };
  std::vector<Frame> stack;
  int lineNo = 0;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t nl = text.find('\n', pos);
    std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
    lineNo++;
    size_t hash = line.find('#');
    if (hash != std::string::npos) line.erase(hash);
    line = trim(line);
    if (line.empty()) continue;
    auto fail = [&](const std::string& m) {
      error = "line " + std::to_string(lineNo) + ": " + m;
      return false;
    };
    std::string l = lower(line);
    if (l.compare(0, 5, "name:") == 0) {
      out.name = trim(line.substr(5));
      cutName(out.name);
      continue;
    }
    std::vector<std::string> w = words(line);
    if (w.empty()) continue;  // only commas
    std::string w0 = lower(w[0]);
    if (w0 == "repeat" || (w.size() == 2 && lower(w[1]) == "x") || (w.size() == 1 && w0.size() > 1 && w0.back() == 'x')) {
      float n;
      std::string ns = w0 == "repeat" ? (w.size() > 1 ? w[1] : "") : w0.back() == 'x' ? w0.substr(0, w0.size() - 1) : w0;
      if (w0 == "repeat" && w.size() != 2) return fail("use: repeat <times>");
      if (!number(lower(ns), n) || n < 1 || n > 100 || n != (int)n) return fail("repeat needs a whole number 1..100");
      stack.push_back({out.steps.size(), (int)n});
      continue;
    }
    if (w0 == "end") {
      if (stack.empty()) return fail("'end' without 'repeat'");
      Frame f = stack.back();
      stack.pop_back();
      std::vector<Step> body(out.steps.begin() + f.start, out.steps.end());
      if (body.empty()) return fail("empty repeat");
      for (int i = 1; i < f.times; i++)
        for (auto& s : body)
          if (!add(out, s, error)) return fail(error);
      continue;
    }
    Step s;
    if (!length(w[0], s.durS, s.distM)) return fail("'" + w[0] + "' is not a length (5:00, 90s, 5min, 400m, 1.5km)");
    if (w.size() < 2) return fail("speed missing (a number, a ramp like 6-9, '-' or 'hr 140')");
    size_t i = 1;
    if (lower(w[1]) == "hr") {
      float hr;
      if (w.size() < 3 || !number(w[2], hr) || hr < 60 || hr > 220) return fail("hr needs a heart rate 60..220");
      s.hr = (uint8_t)hr;
      i = 3;
      if (i < w.size() && lower(w[i]) == "max") {
        float mx;
        if (i + 1 >= w.size() || !number(stripUnit(w[i + 1]), mx) || mx <= 0) return fail("max needs a speed");
        s.hrMax = mx;
        i += 2;
      }
    } else {
      if (!range(stripUnit(w[1]), s.speed0, s.speed1)) return fail("'" + w[1] + "' is not a speed");
      if (s.speed0 != kKeep && (s.speed0 > 30 || s.speed1 > 30)) return fail("speed above 30 km/h");
      i = 2;
    }
    if (i < w.size()) {
      if (!range(stripUnit(w[i]), s.incl0, s.incl1)) return fail("'" + w[i] + "' is not an incline");
      if (s.incl0 != kKeep && (s.incl0 > 40 || s.incl1 > 40)) return fail("incline above 40 %");
      i++;
    }
    if (i < w.size()) return fail("unexpected '" + w[i] + "'");
    if (!add(out, s, error)) return fail(error);
  }
  if (!stack.empty()) {
    error = "'repeat' without 'end'";
    return false;
  }
  if (out.steps.empty()) {
    error = "no steps";
    return false;
  }
  totals(out);
  return true;
}

bool parseZwo(const std::string& xml, float threshold, Program& out, std::string& error) {
  out = Program();
  out.name = elementText(xml, "name");
  cutName(out.name);
  if (threshold <= 0) threshold = 10;
  bool ok = true;
  auto spd = [&](float frac) { return roundf(frac * threshold * 10) / 10; };
  eachTag(xml, [&](const std::string& name, const std::string& tag, size_t) {
    if (!ok) return;
    Step s;
    if (name == "row") {  // <row duration="hh:mm:ss" speed= inclination=
      uint32_t d = 0, m = 0;
      if (!length(trim(attr(tag, "duration")), d, m) || !d) { error = "row without a valid duration"; ok = false; return; }
      s.durS = d;
      float v = attrF(tag, "speed", -1);
      if (v >= 0) s.speed0 = s.speed1 = v;
      v = attrF(tag, "inclination", kKeep);
      if (v != kKeep) s.incl0 = s.incl1 = v < 0 ? 0 : v;
      ok = add(out, s, error);
      return;
    }
    float dur = attrF(tag, "Duration", 0);
    if (name == "steadystate" || name == "warmup" || name == "cooldown" || name == "ramp" || name == "freeride" ||
        name == "freerun" || name == "maxeffort") {
      if (dur <= 0) return;
      s.durS = (uint32_t)(dur + 0.5f);
      if (name == "steadystate") {
        s.speed0 = s.speed1 = spd(attrF(tag, "Power", attrF(tag, "PowerLow", 0.6f)));
      } else if (name == "freeride" || name == "freerun") {
        // keep
      } else if (name == "maxeffort") {
        s.speed0 = s.speed1 = spd(1.2f);
      } else {
        s.speed0 = spd(attrF(tag, "PowerLow", 0.5f));
        s.speed1 = spd(attrF(tag, "PowerHigh", attrF(tag, "PowerLow", 0.5f)));
      }
      ok = add(out, s, error);
    } else if (name == "intervalst") {
      int rep = (int)attrF(tag, "Repeat", 1);
      if (rep < 1) rep = 1;
      if (rep > 100) rep = 100;
      float on = attrF(tag, "OnDuration", 0), off = attrF(tag, "OffDuration", 0);
      float onP = attrF(tag, "OnPower", attrF(tag, "PowerOnHigh", 1.0f));
      float offP = attrF(tag, "OffPower", attrF(tag, "PowerOffLow", 0.6f));
      for (int i = 0; i < rep && ok; i++) {
        if (on > 0) {
          Step a;
          a.durS = (uint32_t)(on + 0.5f);
          a.speed0 = a.speed1 = spd(onP);
          ok = add(out, a, error);
        }
        if (off > 0 && ok) {
          Step b;
          b.durS = (uint32_t)(off + 0.5f);
          b.speed0 = b.speed1 = spd(offP);
          ok = add(out, b, error);
        }
      }
    }
  });
  if (!ok) return false;
  if (out.steps.empty()) {
    error = "no workout steps found";
    return false;
  }
  totals(out);
  return true;
}

bool parse(const std::string& text, float thresholdKmh, Program& out, std::string& error) {
  std::string l = lower(text.substr(0, 4000));
  if (l.find("<workout_file") != std::string::npos || l.find("<workout>") != std::string::npos ||
      l.find("<row ") != std::string::npos)
    return parseZwo(text, thresholdKmh, out, error);
  if (l.find("<gpx") != std::string::npos) {
    error = "GPX: convert it on the web page (Programs card)";
    return false;
  }
  return parseText(text, out, error);
}

float hrNextSpeed(float speed, int hr, int target, float maxSpeed) {
  if (hr <= 0 || target <= 0) return speed;  // no heart rate: hold
  int diff = target - hr;
  float d = 0;
  if (diff > 15) d = 0.4f;
  else if (diff > 5) d = 0.2f;
  else if (diff < -15) d = -0.5f;
  else if (diff < -5) d = -0.2f;
  float v = roundf((speed + d) * 10) / 10;
  if (v < 1.0f) v = 1.0f;
  if (maxSpeed > 0 && v > maxSpeed) v = maxSpeed;
  return v;
}

float runningPowerW(float kmh, float gradePct, float kg) {
  if (kmh <= 0.3f || kg <= 0) return 0;
  float v = kmh / 3.6f;
  // Energy per kg per metre on the flat: ~1.04 J when running, less when walking; blended between 5 and 8 km/h.
  float c = kmh <= 5 ? 0.6f : kmh >= 8 ? 1.04f : 0.6f + (kmh - 5) / 3 * 0.44f;
  float grade = gradePct / 100.0f;
  if (grade < 0) grade = 0;
  return kg * v * (c + 9.81f * grade);
}

// ---------- Runner ----------

void Runner::begin(const Program* p, float currentSpeed, float currentIncline) {
  p_ = p;
  totalMs_ = 0;
  dist_ = 0;
  speed_ = roundf(currentSpeed * 10) / 10;
  incl_ = roundf(currentIncline);
  done_ = !p || p->steps.empty();
  if (!done_) enter(0);
}

bool Runner::hrMode() const { return !done_ && p_->steps[idx_].hr > 0; }

void Runner::enter(size_t i) {
  idx_ = i;
  stepMs_ = 0;
  stepDist_ = 0;
  hrMs_ = 0;
  if (idx_ >= p_->steps.size()) {
    done_ = true;
    return;
  }
  compute();
}

void Runner::compute() {
  const Step& s = p_->steps[idx_];
  float f = 0;
  if (s.durS) f = stepMs_ / 1000.0f / s.durS;
  else if (s.distM) f = stepDist_ / s.distM;
  if (f > 1) f = 1;
  if (s.hr) {
    if (stepMs_ == 0 && s.speed0 != kKeep) speed_ = s.speed0;  // start speed (only on entry; afterwards hr decides)
  } else if (s.speed0 != kKeep) {
    speed_ = roundf((s.speed0 + (s.speed1 - s.speed0) * f) * 10) / 10;
  }
  if (s.incl0 != kKeep) incl_ = roundf(s.incl0 + (s.incl1 - s.incl0) * f);
}

void Runner::tick(uint32_t dtMs, float beltKmh, int hr, float maxSpeed) {
  if (done_) return;
  stepMs_ += dtMs;
  totalMs_ += dtMs;
  float dm = beltKmh > 0 ? beltKmh / 3.6f * dtMs / 1000.0f : 0;
  stepDist_ += dm;
  dist_ += dm;
  const Step& s = p_->steps[idx_];
  if ((s.durS && stepMs_ >= (uint64_t)s.durS * 1000) || (!s.durS && stepDist_ >= s.distM)) {
    enter(idx_ + 1);
    return;
  }
  if (s.hr) {
    hrMs_ += dtMs;
    if (hrMs_ >= kHrEveryS * 1000) {
      hrMs_ = 0;
      float mx = s.hrMax > 0 && (maxSpeed <= 0 || s.hrMax < maxSpeed) ? s.hrMax : maxSpeed;
      speed_ = hrNextSpeed(speed_, hr, s.hr, mx);
    }
  }
  compute();
}

void Runner::skip() {
  if (!done_) enter(idx_ + 1);
}

uint32_t Runner::stepLeftS() const {
  if (done_) return 0;
  const Step& s = p_->steps[idx_];
  uint64_t ms = (uint64_t)s.durS * 1000;
  return s.durS && stepMs_ < ms ? (uint32_t)((ms - stepMs_ + 999) / 1000) : 0;
}

uint32_t Runner::stepLeftM() const {
  if (done_) return 0;
  const Step& s = p_->steps[idx_];
  return !s.durS && stepDist_ < s.distM ? (uint32_t)(s.distM - stepDist_ + 0.5f) : 0;
}

}  // namespace workout
