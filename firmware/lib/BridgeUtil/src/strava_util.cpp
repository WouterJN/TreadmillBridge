#include "strava_util.h"

#include <stdio.h>

#include <ctype.h>
#include <stdlib.h>

namespace bridge {

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c = (char)tolower((unsigned char)c);
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

std::string queryParam(const std::string& url, const char* key) {
  size_t q = url.find('?');
  size_t p = q == std::string::npos ? 0 : q + 1;
  std::string k = std::string(key) + "=";
  while (p < url.size()) {
    size_t amp = url.find_first_of("&#", p);
    if (amp == std::string::npos) amp = url.size();
    if (url.compare(p, k.size(), k) == 0) {
      std::string out;
      for (size_t i = p + k.size(); i < amp; i++) {
        char c = url[i];
        if (c == '+') c = ' ';
        else if (c == '%' && i + 2 < amp && hexVal(url[i + 1]) >= 0 && hexVal(url[i + 2]) >= 0) {
          c = (char)(hexVal(url[i + 1]) * 16 + hexVal(url[i + 2]));
          i += 2;
        }
        out += c;
      }
      return out;
    }
    if (amp < url.size() && url[amp] == '#') break;
    p = amp + 1;
  }
  return "";
}

bool stravaCodeFrom(const std::string& raw, std::string& code, std::string& state, std::string& scope, std::string& error) {
  std::string in;
  for (char c : raw)
    if (!isspace((unsigned char)c)) in += c;
  code.clear();
  state.clear();
  scope.clear();
  if (in.empty()) { error = "paste the address of the page Strava sent you to"; return false; }
  if (in.find('=') == std::string::npos) {  // only the code
    for (char c : in)
      if (!isalnum((unsigned char)c)) { error = "that does not look like a Strava code"; return false; }
    code = in;
    return true;
  }
  std::string e = queryParam(in, "error");
  if (!e.empty()) { error = e == "access_denied" ? "access was not allowed at Strava" : "Strava said: " + e; return false; }
  code = queryParam(in, "code");
  state = queryParam(in, "state");
  scope = queryParam(in, "scope");
  if (code.empty()) { error = "no code in that address"; return false; }
  for (char c : code)
    if (!isalnum((unsigned char)c)) { code.clear(); error = "that does not look like a Strava code"; return false; }
  return true;
}

std::string urlEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string o;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
    else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
  }
  return o;
}

uint64_t stravaDuplicateId(const std::string& err) {
  if (err.find("duplicate") == std::string::npos) return 0;
  size_t p = err.find("/activities/");
  if (p != std::string::npos) p += 12;
  else {
    p = err.find("activity ");
    if (p == std::string::npos) return 0;
    p += 9;
  }
  uint64_t v = 0;
  bool any = false;
  for (; p < err.size() && isdigit((unsigned char)err[p]); p++) { v = v * 10 + (uint64_t)(err[p] - '0'); any = true; }
  return any ? v : 0;
}

std::string multipartField(const std::string& b, const char* name, const std::string& value) {
  return "--" + b + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n";
}

std::string multipartFileHead(const std::string& b, const char* name, const std::string& filename, const char* type) {
  return "--" + b + "\r\nContent-Disposition: form-data; name=\"" + name + "\"; filename=\"" + filename +
         "\"\r\nContent-Type: " + type + "\r\n\r\n";
}

std::string multipartEnd(const std::string& b) { return "\r\n--" + b + "--\r\n"; }

const char* stravaSportType(float avgKmh) { return avgKmh < 7.0f ? "Walk" : "Run"; }

std::string fmtDuration(uint32_t s) {
  char b[16];
  if (s >= 3600) snprintf(b, sizeof(b), "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
  else snprintf(b, sizeof(b), "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
  return b;
}

std::string workoutText(const TcxLap& lap, bool walk) {
  char b[200];
  double km = lap.distM / 1000.0;
  double kmh = lap.timeS ? lap.distM * 3.6 / lap.timeS : 0;
  int n = snprintf(b, sizeof(b), "Treadmill %s: %.2f km in %s", walk ? "walk" : "run", km, fmtDuration(lap.timeS).c_str());
  if (kmh > 0.5) {
    uint32_t pace = (uint32_t)(3600.0 / kmh + 0.5);  // s per km
    n += snprintf(b + n, sizeof(b) - n, " \xC2\xB7 %.1f km/h \xC2\xB7 %u:%02u /km", kmh, (unsigned)(pace / 60), (unsigned)(pace % 60));
  }
  if (lap.kcal) n += snprintf(b + n, sizeof(b) - n, " \xC2\xB7 %u kcal", (unsigned)lap.kcal);
  if (lap.ascentM) n += snprintf(b + n, sizeof(b) - n, " \xC2\xB7 \xE2\x86\x91 %u m", (unsigned)lap.ascentM);
  if (lap.avgHr) n += snprintf(b + n, sizeof(b) - n, " \xC2\xB7 \xE2\x99\xA5 %u", (unsigned)lap.avgHr);
  return b;
}

static std::string jsonStr(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if ((unsigned char)c < 0x20) continue;
    o += c;
  }
  return o + "\"";
}

std::string workoutJson(const TcxLap& lap, bool walk, const std::string& startIso, const std::string& bridgeName,
                        const std::string& baseUrl) {
  char b[400];
  double kmh = lap.timeS ? lap.distM * 3.6 / lap.timeS : 0;
  snprintf(b, sizeof(b),
           ",\"start_epoch\":%u,\"sport\":\"%s\",\"duration_s\":%u,\"distance_m\":%u,\"avg_kmh\":%.2f,\"max_kmh\":%.2f,"
           "\"kcal\":%u,\"steps\":%u",
           (unsigned)lap.start, walk ? "walk" : "run", (unsigned)lap.timeS, (unsigned)lap.distM, kmh, lap.maxSpeed100 / 100.0,
           (unsigned)lap.kcal, (unsigned)lap.steps);
  std::string o = "{\"event\":\"workout_finished\",\"bridge\":" + jsonStr(bridgeName) + ",\"start\":" + jsonStr(startIso) + b;
  if (lap.avgHr) o += ",\"avg_hr\":" + std::to_string(lap.avgHr) + ",\"max_hr\":" + std::to_string(lap.maxHr);
  if (lap.ascentM) o += ",\"elevation_m\":" + std::to_string(lap.ascentM);
  o += ",\"text\":" + jsonStr(workoutText(lap, walk));
  std::string q = "?start=" + std::to_string(lap.start);
  o += ",\"tcx\":" + jsonStr(baseUrl + "/api/workout.tcx" + q) + ",\"fit\":" + jsonStr(baseUrl + "/api/workout.fit" + q) + "}";
  return o;
}

std::string urlHost(const std::string& url) {
  size_t p = url.find("://");
  p = p == std::string::npos ? 0 : p + 3;
  size_t e = url.find_first_of(":/?#", p);
  return url.substr(p, e == std::string::npos ? std::string::npos : e - p);
}

}  // namespace bridge
