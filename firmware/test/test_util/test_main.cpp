// Run on the laptop: pio test -e native
#include <string.h>
#include <time.h>

#include <array>
#include <string>
#include <unity.h>

#include <initializer_list>
#include <vector>

#include "adv_build.h"
#include "ble_adv.h"
#include "bridge_json.h"
#include "line_ring.h"
#include "text.h"
#include "track.h"
#include "fit.h"
#include "release_pick.h"
#include "rsc.h"
#include "strava_util.h"
#include "tcx.h"
#include "update_due.h"
#include "version.h"

using namespace bridge;

void setUp() {}
void tearDown() {}

// ---------- JSON ----------

void test_json_value() {
  std::string j = R"({"backup": "treadmill-bridge", "n":12,"f":-1.5, "b":true, "z":null, "e":"",
    "esc":"a\"b\\c\nd", "u":"Ax", "name":"key", "key" : "value"})";
  std::string v;
  TEST_ASSERT_TRUE(jsonValue(j, "backup", v));
  TEST_ASSERT_EQUAL_STRING("treadmill-bridge", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "n", v));
  TEST_ASSERT_EQUAL_STRING("12", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "f", v));
  TEST_ASSERT_EQUAL_STRING("-1.5", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "b", v));
  TEST_ASSERT_EQUAL_STRING("true", v.c_str());
  TEST_ASSERT_FALSE(jsonValue(j, "z", v));        // null = missing
  TEST_ASSERT_FALSE(jsonValue(j, "missing", v));
  TEST_ASSERT_TRUE(jsonValue(j, "e", v));
  TEST_ASSERT_EQUAL_STRING("", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "esc", v));
  TEST_ASSERT_EQUAL_STRING("a\"b\\c\nd", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "u", v));
  TEST_ASSERT_EQUAL_STRING("Ax", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "key", v));         // "key" first appears as a value, then as a key
  TEST_ASSERT_EQUAL_STRING("value", v.c_str());
}

void test_json_backup_roundtrip_shape() {
  // the shape of /api/backup: settings and stats objects
  std::string j = "{\"backup\":\"treadmill-bridge\",\"firmware\":\"0.15.0\",\"settings\":{\"max_speed\":12,"
                  "\"bridge_name\":\"My, \\\"bridge\\\"\"},\"stats\":{\"dist_m\":415100}}";
  std::string v;
  TEST_ASSERT_TRUE(jsonValue(j, "bridge_name", v));
  TEST_ASSERT_EQUAL_STRING("My, \"bridge\"", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "max_speed", v));
  TEST_ASSERT_EQUAL_STRING("12", v.c_str());
  TEST_ASSERT_TRUE(jsonValue(j, "dist_m", v));
  TEST_ASSERT_EQUAL_STRING("415100", v.c_str());
  TEST_ASSERT_FALSE(jsonValue(j, "settings", v));  // an object is not a scalar value
}

void test_json_array_objects() {
  std::string j = R"([{"a":1,"o":{"x":"}"}}, {"a":"[2]"} ,{}])";
  auto objs = jsonArrayObjects(j);
  TEST_ASSERT_EQUAL(3, objs.size());
  std::string v;
  TEST_ASSERT_TRUE(jsonTopLevel(j, objs[0].first, objs[0].second, "a", v));
  TEST_ASSERT_EQUAL_STRING("1", v.c_str());
  TEST_ASSERT_FALSE(jsonTopLevel(j, objs[0].first, objs[0].second, "x", v));  // nested: not top level
  TEST_ASSERT_TRUE(jsonTopLevel(j, objs[1].first, objs[1].second, "a", v));
  TEST_ASSERT_EQUAL_STRING("[2]", v.c_str());
  TEST_ASSERT_EQUAL(0, jsonArrayObjects("[]").size());
  TEST_ASSERT_EQUAL(0, jsonArrayObjects("{\"message\":\"Not Found\"}").size());
}

// ---------- versions ----------

void test_version_compare() {
  TEST_ASSERT_EQUAL(0, versionCompare("0.15.0", "v0.15.0"));
  TEST_ASSERT_TRUE(versionCompare("0.15.0", "0.14.9") > 0);
  TEST_ASSERT_TRUE(versionCompare("0.9.0", "0.10.0") < 0);
  TEST_ASSERT_TRUE(versionCompare("1.0.0", "0.99.99") > 0);
  TEST_ASSERT_TRUE(versionCompare("0.16.0-beta.1", "0.16.0") < 0);
  TEST_ASSERT_TRUE(versionCompare("0.16.0-beta.1", "0.15.0") > 0);
  TEST_ASSERT_TRUE(versionCompare("0.16.0-beta.2", "0.16.0-beta.10") < 0);
  TEST_ASSERT_TRUE(versionCompare("0.16.0-beta.9", "0.16.0-rc.1") < 0);
  TEST_ASSERT_TRUE(versionCompare("0.16.0-beta", "0.16.0-beta.1") < 0);
  TEST_ASSERT_TRUE(versionIsPrerelease("v0.16.0-rc.1"));
  TEST_ASSERT_FALSE(versionIsPrerelease("0.16.0"));
}

// ---------- release picking ----------

static const char* kReleases = R"([
 {"html_url":"https://github.com/o/r/releases/tag/v0.16.0-beta.1","id":3,
  "author":{"login":"o","html_url":"https://github.com/o"},
  "tag_name":"v0.16.0-beta.1","draft":false,"prerelease":true,
  "assets":[{"name":"treadmill-bridge-ota.bin","browser_download_url":"https://github.com/o/r/releases/download/v0.16.0-beta.1/treadmill-bridge-ota.bin"}],
  "body":"notes with } and { and \"tag_name\":\"v9.9.9\""},
 {"html_url":"https://github.com/o/r/releases/tag/v0.17.0","tag_name":"v0.17.0","draft":true,"prerelease":false,"assets":[]},
 {"html_url":"https://github.com/o/r/releases/tag/v0.15.0","author":{"html_url":"https://github.com/o"},
  "tag_name":"v0.15.0","draft":false,"prerelease":false,
  "assets":[{"browser_download_url":"https://github.com/o/r/releases/download/v0.15.0/treadmill-bridge-full.bin"},
            {"browser_download_url":"https://github.com/o/r/releases/download/v0.15.0/treadmill-bridge-ota.bin"}]},
 {"html_url":"https://github.com/o/r/releases/tag/v0.14.0","tag_name":"v0.14.0","draft":false,"prerelease":false,
  "assets":[{"browser_download_url":"https://github.com/o/r/releases/download/v0.14.0/treadmill-bridge-ota.bin"}]}
])";

void test_pick_stable() {
  Release r;
  TEST_ASSERT_TRUE(pickRelease(kReleases, false, "treadmill-bridge-ota.bin", r));
  TEST_ASSERT_EQUAL_STRING("0.15.0", r.version.c_str());
  TEST_ASSERT_EQUAL_STRING("https://github.com/o/r/releases/tag/v0.15.0", r.page.c_str());
  TEST_ASSERT_EQUAL_STRING("https://github.com/o/r/releases/download/v0.15.0/treadmill-bridge-ota.bin", r.asset.c_str());
  TEST_ASSERT_FALSE(r.prerelease);
}

void test_pick_beta() {
  Release r;
  TEST_ASSERT_TRUE(pickRelease(kReleases, true, "treadmill-bridge-ota.bin", r));
  TEST_ASSERT_EQUAL_STRING("0.16.0-beta.1", r.version.c_str());
  TEST_ASSERT_TRUE(r.prerelease);
  TEST_ASSERT_EQUAL_STRING("https://github.com/o/r/releases/tag/v0.16.0-beta.1", r.page.c_str());
}

// The beta channel asks for one release: a pre-release, or the stable one that came after it.
void test_pick_newest_only() {
  const char* asset = "treadmill-bridge-ota.bin";
  Release r;
  const char* pre = R"([{"tag_name":"v0.22.0-beta.1","draft":false,"prerelease":true,
    "assets":[{"browser_download_url":"https://github.com/o/r/releases/download/v0.22.0-beta.1/treadmill-bridge-ota.bin"}]}])";
  TEST_ASSERT_TRUE(pickRelease(pre, true, asset, r));
  TEST_ASSERT_EQUAL_STRING("0.22.0-beta.1", r.version.c_str());
  TEST_ASSERT_TRUE(r.asset.size() > 0);
  const char* stable = R"([{"tag_name":"v0.22.0","draft":false,"prerelease":false,
    "assets":[{"browser_download_url":"https://github.com/o/r/releases/download/v0.22.0/treadmill-bridge-ota.bin"}]}])";
  TEST_ASSERT_TRUE(pickRelease(stable, true, asset, r));
  TEST_ASSERT_EQUAL_STRING("0.22.0", r.version.c_str());
  TEST_ASSERT_TRUE(versionCompare(r.version, "0.22.0-beta.1") > 0);
}

void test_pick_prefers_release_with_asset() {
  const char* j = R"([{"tag_name":"v0.20.0","assets":[]},
    {"tag_name":"v0.19.0","assets":[{"browser_download_url":"https://github.com/o/r/releases/download/v0.19.0/treadmill-bridge-ota.bin"}]}])";
  Release r;
  TEST_ASSERT_TRUE(pickRelease(j, false, "treadmill-bridge-ota.bin", r));
  TEST_ASSERT_EQUAL_STRING("0.19.0", r.version.c_str());
  // only releases without the asset: still reported (so the page can say so)
  TEST_ASSERT_TRUE(pickRelease(R"([{"tag_name":"v0.20.0","assets":[]}])", false, "treadmill-bridge-ota.bin", r));
  TEST_ASSERT_EQUAL_STRING("0.20.0", r.version.c_str());
  TEST_ASSERT_EQUAL(0, r.asset.size());
  TEST_ASSERT_FALSE(pickRelease("[]", true, "treadmill-bridge-ota.bin", r));
}

// A file elsewhere than in a GitHub release is never offered for installing.
void test_pick_only_github() {
  const char* j = R"([{"tag_name":"v0.21.0","assets":[
      {"browser_download_url":"https://evil.example/o/r/releases/download/v0.21.0/treadmill-bridge-ota.bin"},
      {"browser_download_url":"https://github.com.evil.example/releases/download/v0.21.0/treadmill-bridge-ota.bin"},
      {"browser_download_url":"http://github.com/o/r/releases/download/v0.21.0/treadmill-bridge-ota.bin"},
      {"browser_download_url":"https://github.com/o/r/raw/main/treadmill-bridge-ota.bin"}]}])";
  Release r;
  TEST_ASSERT_TRUE(pickRelease(j, false, "treadmill-bridge-ota.bin", r));
  TEST_ASSERT_EQUAL(0, r.asset.size());
}

// ---------- TCX ----------

void test_iso_utc() {
  TEST_ASSERT_EQUAL_STRING("1970-01-01T00:00:00Z", isoUtc(0).c_str());
  TEST_ASSERT_EQUAL_STRING("2026-12-08T10:19:04Z", isoUtc(1796725144).c_str());
}

void test_tcx() {
  TcxLap lap;
  lap.start = 1796725144;
  lap.timeS = 600;
  lap.distM = 1000;
  lap.maxSpeed100 = 720;  // 7.2 km/h = 2 m/s
  lap.kcal = 70000;       // capped at 65535
  lap.steps = 1234;
  lap.avgHr = 120;
  lap.maxHr = 140;
  std::string h = tcxHead(lap);
  TEST_ASSERT_NOT_NULL(strstr(h.c_str(), "<Id>2026-12-08T10:19:04Z</Id>"));
  TEST_ASSERT_NOT_NULL(strstr(h.c_str(), "<MaximumSpeed>2.000</MaximumSpeed>"));
  TEST_ASSERT_NOT_NULL(strstr(h.c_str(), "<Calories>65535</Calories>"));
  TEST_ASSERT_NOT_NULL(strstr(h.c_str(), "<AverageHeartRateBpm><Value>120</Value>"));
  TcxPoint p;
  p.t = 65;
  p.distM = 98;
  p.speed100 = 540;  // 1.5 m/s
  char buf[kTcxPointMax];
  std::string a(buf, tcxPoint(lap, p, buf));
  TEST_ASSERT_NOT_NULL(strstr(a.c_str(), "<Time>2026-12-08T10:20:09Z</Time><DistanceMeters>98.0</DistanceMeters>"));
  TEST_ASSERT_NULL(strstr(a.c_str(), "HeartRateBpm"));  // no heart rate in this sample
  TEST_ASSERT_NOT_NULL(strstr(a.c_str(), "<ns3:Speed>1.500</ns3:Speed>"));
  p.hr = 131;
  a.assign(buf, tcxPoint(lap, p, buf));
  TEST_ASSERT_NOT_NULL(strstr(a.c_str(), "<HeartRateBpm><Value>131</Value></HeartRateBpm>"));
  std::string t = tcxTail(lap);
  TEST_ASSERT_NOT_NULL(strstr(t.c_str(), "1234 steps"));
  TEST_ASSERT_NOT_NULL(strstr(t.c_str(), "</TrainingCenterDatabase>"));
  lap.avgHr = 0;
  TEST_ASSERT_NULL(strstr(tcxHead(lap).c_str(), "HeartRate"));
}

// ---------- footpod (RSC) ----------

void test_rsc_measurement() {
  uint8_t b[8];
  // 3.6 km/h = 1 m/s = 256, walking, cadence 100, 1234 m = 12340 dm
  TEST_ASSERT_EQUAL(8, rscMeasurement(3.6f, 100, true, 1234, b));
  const uint8_t exp[] = {0x02, 0x00, 0x01, 100, 0x34, 0x30, 0x00, 0x00};
  TEST_ASSERT_EQUAL_MEMORY(exp, b, 8);
  // 10.8 km/h = 3 m/s = 768, running flag, no distance
  TEST_ASSERT_EQUAL(4, rscMeasurement(10.8f, 160, false, 0, b));
  TEST_ASSERT_EQUAL(0x04, b[0]);
  TEST_ASSERT_EQUAL(0x00, b[1]);
  TEST_ASSERT_EQUAL(0x03, b[2]);
  TEST_ASSERT_EQUAL(4, rscMeasurement(-1, 0, false, 0, b));
  TEST_ASSERT_EQUAL(0, b[1] | b[2]);
}

void test_cadence() {
  CadenceMeter c;
  uint8_t v = 0;
  for (int i = 0; i <= 20; i++) v = c.update(1000 + i * 2, 5000 + i * 1000);  // 2 steps/s = 120/min
  TEST_ASSERT_EQUAL(120, v);
  v = c.update(1040, 26000);  // standing still for a second: average over 10 s drops a bit
  TEST_ASSERT_TRUE(v > 100 && v < 120);
  for (int i = 0; i < 12; i++) v = c.update(1040, 27000 + i * 1000);
  TEST_ASSERT_EQUAL(0, v);  // stopped
  TEST_ASSERT_EQUAL(0, c.update(5, 40000));  // counter went back: starts over
  TEST_ASSERT_EQUAL(0, rscCadence(0));       // one leg
  TEST_ASSERT_EQUAL(60, rscCadence(120));
  TEST_ASSERT_EQUAL(38, rscCadence(75));
  TEST_ASSERT_EQUAL(128, rscCadence(255));
}

// ---------- Strava ----------

void test_strava_code() {
  std::string code, state, scope, err;
  TEST_ASSERT_TRUE(stravaCodeFrom(" http://localhost/strava?state=ab12&code=0f9e8d7c&scope=read,activity:write ", code, state, scope, err));
  TEST_ASSERT_EQUAL_STRING("0f9e8d7c", code.c_str());
  TEST_ASSERT_EQUAL_STRING("ab12", state.c_str());
  TEST_ASSERT_EQUAL_STRING("read,activity:write", scope.c_str());
  TEST_ASSERT_TRUE(stravaCodeFrom("abc123", code, state, scope, err));
  TEST_ASSERT_EQUAL_STRING("abc123", code.c_str());
  TEST_ASSERT_TRUE(state.empty());
  TEST_ASSERT_FALSE(stravaCodeFrom("http://localhost/strava?state=x&error=access_denied", code, state, scope, err));
  TEST_ASSERT_EQUAL_STRING("access was not allowed at Strava", err.c_str());
  TEST_ASSERT_FALSE(stravaCodeFrom("http://localhost/strava?state=x", code, state, scope, err));
  TEST_ASSERT_FALSE(stravaCodeFrom("", code, state, scope, err));
  TEST_ASSERT_FALSE(stravaCodeFrom("abc<script>", code, state, scope, err));
  TEST_ASSERT_EQUAL_STRING("read,activity:write", queryParam("/x?scope=read%2Cactivity%3Awrite#f", "scope").c_str());
  TEST_ASSERT_EQUAL_STRING("", queryParam("/x?a=1#scope=2", "scope").c_str());
}

void test_strava_misc() {
  TEST_ASSERT_EQUAL_STRING("a%20b%26c%3D%2F-_.~", urlEncode("a b&c=/-_.~").c_str());
  TEST_ASSERT_EQUAL_UINT64(12345678901ULL, stravaDuplicateId("treadmill.tcx duplicate of <a href='/activities/12345678901' target='_blank'>Walk</a>"));
  TEST_ASSERT_EQUAL_UINT64(42, stravaDuplicateId("x duplicate of activity 42"));
  TEST_ASSERT_EQUAL_UINT64(0, stravaDuplicateId("Improperly formatted data."));
  TEST_ASSERT_EQUAL_STRING("--B\r\nContent-Disposition: form-data; name=\"n\"\r\n\r\nv\r\n", multipartField("B", "n", "v").c_str());
  TEST_ASSERT_EQUAL_STRING("--B\r\nContent-Disposition: form-data; name=\"file\"; filename=\"w.tcx\"\r\nContent-Type: application/xml\r\n\r\n",
                           multipartFileHead("B", "file", "w.tcx", "application/xml").c_str());
  TEST_ASSERT_EQUAL_STRING("\r\n--B--\r\n", multipartEnd("B").c_str());
  TEST_ASSERT_EQUAL_STRING("Walk", stravaSportType(5.5f));
  TEST_ASSERT_EQUAL_STRING("Run", stravaSportType(9.0f));
}


// Decodes a FIT file with its own definitions: every message, field values by (global, field) for checks.
struct FitMsg { uint16_t global; std::vector<std::pair<uint8_t, uint32_t>> f; };
static bool fitDecode(const std::vector<uint8_t>& b, std::vector<FitMsg>& out) {
  if (b.size() < 16 || b[0] != 14 || memcmp(&b[8], ".FIT", 4) != 0) return false;
  uint32_t ds = b[4] | b[5] << 8 | b[6] << 16 | (uint32_t)b[7] << 24;
  if (14 + ds + 2 != b.size()) return false;
  if (bridge::fitCrc(0, b.data(), 12) != (uint16_t)(b[12] | b[13] << 8)) return false;
  if (bridge::fitCrc(0, b.data(), b.size()) != 0) return false;  // CRC over everything incl. the CRC = 0
  struct Def { uint16_t global; std::vector<std::array<uint8_t, 3>> f; } defs[16];
  size_t i = 14, end = 14 + ds;
  while (i < end) {
    uint8_t h = b[i++];
    if (h & 0x80) return false;  // no compressed timestamps
    uint8_t local = h & 0x0F;
    if (h & 0x40) {
      Def& d = defs[local];
      d.global = b[i + 2] | b[i + 3] << 8;
      uint8_t n = b[i + 4];
      i += 5;
      d.f.clear();
      for (int k = 0; k < n; k++, i += 3) d.f.push_back({b[i], b[i + 1], b[i + 2]});
    } else {
      Def& d = defs[local];
      FitMsg m{d.global, {}};
      for (auto& f : d.f) {
        uint32_t v = 0;
        for (int k = f[1] - 1; k >= 0; k--) v = v << 8 | b[i + k];
        m.f.push_back({f[0], v});
        i += f[1];
      }
      out.push_back(m);
    }
  }
  return i == end;
}
static uint32_t fitField(const FitMsg& m, uint8_t num) {
  for (auto& f : m.f)
    if (f.first == num) return f.second;
  return 0xDEADBEEF;
}

void test_fit() {
  bridge::TcxLap lap;
  lap.start = 1797184558;
  lap.timeS = 600;
  lap.distM = 1500;
  lap.maxSpeed100 = 1000;
  lap.kcal = 90;
  lap.steps = 1800;
  lap.avgHr = 130;
  lap.maxHr = 150;
  std::vector<uint8_t> b;
  bridge::FitWriter w([&](const uint8_t* p, size_t n) { b.insert(b.end(), p, p + n); }, lap, false, 3, 3600);
  for (uint32_t t = 0; t <= 600; t += 300) {
    bridge::TcxPoint p;
    p.t = t;
    p.distM = t * 2.5;
    p.speed100 = 900;
    p.hr = t ? 140 : 0;
    w.point(p, 2);
  }
  w.finish();
  TEST_ASSERT_EQUAL_UINT32(bridge::FitWriter::fileSize(3), b.size());
  std::vector<FitMsg> m;
  TEST_ASSERT_TRUE(fitDecode(b, m));
  // file_id, start event, 3 records, stop event, lap, session, activity
  TEST_ASSERT_EQUAL(9, (int)m.size());
  TEST_ASSERT_EQUAL(0, m[0].global);
  TEST_ASSERT_EQUAL_UINT32(4, fitField(m[0], 0));
  const uint32_t ts0 = 1797184558 - 631065600;
  TEST_ASSERT_EQUAL(21, m[1].global);
  TEST_ASSERT_EQUAL_UINT32(ts0, fitField(m[1], 253));
  TEST_ASSERT_EQUAL(20, m[3].global);
  TEST_ASSERT_EQUAL_UINT32(ts0 + 300, fitField(m[3], 253));
  TEST_ASSERT_EQUAL_UINT32(75000, fitField(m[3], 5));  // 750 m
  TEST_ASSERT_EQUAL_UINT32(2500, fitField(m[3], 6));   // 9 km/h = 2.5 m/s
  TEST_ASSERT_EQUAL_UINT32(140, fitField(m[3], 3));
  TEST_ASSERT_EQUAL_UINT32(200, fitField(m[3], 9));    // 2 %
  TEST_ASSERT_EQUAL_UINT32(0xFF, fitField(m[2], 3));   // no heart rate
  TEST_ASSERT_EQUAL(19, m[6].global);
  TEST_ASSERT_EQUAL(18, m[7].global);
  TEST_ASSERT_EQUAL_UINT32(600000, fitField(m[7], 7));
  TEST_ASSERT_EQUAL_UINT32(150000, fitField(m[7], 9));
  TEST_ASSERT_EQUAL_UINT32(2500, fitField(m[7], 14));  // avg 1500 m / 600 s
  TEST_ASSERT_EQUAL_UINT32(2778, fitField(m[7], 15));  // max 10 km/h
  TEST_ASSERT_EQUAL_UINT32(1, fitField(m[7], 5));      // running
  TEST_ASSERT_EQUAL_UINT32(1, fitField(m[7], 6));      // treadmill
  TEST_ASSERT_EQUAL_UINT32(900, fitField(m[7], 10));   // strides
  TEST_ASSERT_EQUAL(34, m[8].global);
  TEST_ASSERT_EQUAL_UINT32(ts0 + 600 + 3600, fitField(m[8], 5));
  // a walk
  b.clear();
  bridge::FitWriter w2([&](const uint8_t* p, size_t n) { b.insert(b.end(), p, p + n); }, lap, true, 0, 0);
  w2.finish();
  m.clear();
  TEST_ASSERT_TRUE(fitDecode(b, m));
  TEST_ASSERT_EQUAL_UINT32(11, fitField(m[m.size() - 2], 5));
  TEST_ASSERT_EQUAL_UINT32(27, fitField(m[m.size() - 2], 6));
}

void test_workout_text() {
  bridge::TcxLap lap;
  lap.start = 1797184558;
  lap.timeS = 3646;
  lap.distM = 10070;
  lap.maxSpeed100 = 1150;
  lap.kcal = 650;
  lap.steps = 9000;
  lap.avgHr = 142;
  lap.maxHr = 171;
  TEST_ASSERT_EQUAL_STRING("1:00:46", bridge::fmtDuration(3646).c_str());
  TEST_ASSERT_EQUAL_STRING("9:05", bridge::fmtDuration(545).c_str());
  TEST_ASSERT_EQUAL_STRING("Treadmill run: 10.07 km in 1:00:46 \xC2\xB7 9.9 km/h \xC2\xB7 6:02 /km \xC2\xB7 650 kcal \xC2\xB7 \xE2\x99\xA5 142",
                           bridge::workoutText(lap, false).c_str());
  std::string j = bridge::workoutJson(lap, false, "2026-12-13T18:55:58+01:00", "TR200i \"Bridge\"", "http://192.0.2.5");
  TEST_ASSERT_EQUAL_STRING(
      "{\"event\":\"workout_finished\",\"bridge\":\"TR200i \\\"Bridge\\\"\",\"start\":\"2026-12-13T18:55:58+01:00\","
      "\"start_epoch\":1797184558,\"sport\":\"run\",\"duration_s\":3646,\"distance_m\":10070,\"avg_kmh\":9.94,"
      "\"max_kmh\":11.50,\"kcal\":650,\"steps\":9000,\"avg_hr\":142,\"max_hr\":171,"
      "\"text\":\"Treadmill run: 10.07 km in 1:00:46 \xC2\xB7 9.9 km/h \xC2\xB7 6:02 /km \xC2\xB7 650 kcal \xC2\xB7 \xE2\x99\xA5 142\","
      "\"tcx\":\"http://192.0.2.5/api/workout.tcx?start=1797184558\",\"fit\":\"http://192.0.2.5/api/workout.fit?start=1797184558\"}",
      j.c_str());
  TEST_ASSERT_EQUAL_STRING("ntfy.sh", bridge::urlHost("https://ntfy.sh/my-topic").c_str());
  TEST_ASSERT_EQUAL_STRING("192.168.1.5", bridge::urlHost("http://192.168.1.5:8080/hook?x=1").c_str());
}

static std::string ringRead(const bridge::LineRing<64>& r, uint32_t since, size_t max, uint32_t& next, bool mem = true) {
  std::string o;
  next = r.read(since, max, [&](size_t) { return mem; }, [&](char c) { o += c; });
  return o;
}

static void test_line_ring() {
  bridge::LineRing<64> r;
  uint32_t n = 9;
  TEST_ASSERT_EQUAL_STRING("", ringRead(r, 0, 100, n).c_str());
  TEST_ASSERT_EQUAL(0, n);
  r.add("one");
  r.add("two\nlines");
  r.add("");
  TEST_ASSERT_EQUAL_STRING("one\ntwo lines\n\n", ringRead(r, 0, 100, n).c_str());
  TEST_ASSERT_EQUAL(3, n);
  TEST_ASSERT_EQUAL_STRING("", ringRead(r, 3, 100, n).c_str());
  TEST_ASSERT_EQUAL_STRING("one\n", ringRead(r, 0, 1, n).c_str());  // always at least one line
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL_STRING("", ringRead(r, 1, 100, n, false).c_str());  // no memory: the same place again
  TEST_ASSERT_EQUAL(1, n);
  for (int i = 3; i < 500; i++) {  // goes round many times; compare with a plain list
    r.add(("line " + std::to_string(i) + std::string(i % 13, 'x')).c_str());
    std::string want;
    for (uint32_t k = r.oldest(); k < r.next(); k++) want += "line " + std::to_string(k) + std::string(k % 13, 'x') + "\n";
    if (r.oldest() < 3) continue;
    TEST_ASSERT_TRUE(r.count() >= 3 && want.size() <= 64);
    TEST_ASSERT_EQUAL_STRING(want.c_str(), ringRead(r, 0, 1000, n).c_str());
    std::string parts;
    for (uint32_t at = 0;; at = n) {
      std::string p = ringRead(r, at, 20, n);
      if (p.empty()) break;
      parts += p;
    }
    TEST_ASSERT_EQUAL_STRING(want.c_str(), parts.c_str());
  }
  r.add(std::string(300, 'y').c_str());  // too long: cut
  TEST_ASSERT_EQUAL(32 + 1, ringRead(r, r.next() - 1, 100, n).size());
  TEST_ASSERT_EQUAL_STRING(ringRead(r, 0, 1000, n).c_str(), ringRead(r, 99999, 1000, n).c_str());  // page from before a restart
}

// The numbers begin elsewhere at every start: a page from before the restart gets the first lines too.
static void test_line_ring_restart() {
  bridge::LineRing<64> r;
  uint32_t n = 0;
  r.startAt(70000);
  TEST_ASSERT_EQUAL_STRING("", ringRead(r, 0, 100, n).c_str());
  for (const char* s : {"start reason", "two", "three"}) r.add(s);
  TEST_ASSERT_EQUAL_STRING("start reason\ntwo\nthree\n", ringRead(r, 2, 100, n).c_str());  // it had 2 lines of the old log
  TEST_ASSERT_EQUAL(70003, n);
  TEST_ASSERT_EQUAL_STRING("", ringRead(r, n, 100, n).c_str());
  TEST_ASSERT_EQUAL_STRING("three\n", ringRead(r, 70002, 100, n).c_str());
  r.startAt(5);  // only before the first line
  TEST_ASSERT_EQUAL(70003, r.next());
}

static size_t trackRoundTrip(const std::vector<bridge::TrackSample>& v, uint16_t every) {
  bridge::TrackCodec enc(every), dec(every);
  std::vector<uint8_t> d;
  for (auto& s : v) {
    uint8_t b[bridge::TrackCodec::kMaxBytes];
    size_t n = enc.encode(s, b);
    TEST_ASSERT_TRUE(n <= sizeof(b));
    d.insert(d.end(), b, b + n);
  }
  size_t at = 0;
  auto get = [&]() { return at < d.size() ? (int)d[at++] : -1; };
  bridge::TrackSample s;
  for (auto& w : v) {
    TEST_ASSERT_TRUE(dec.decode(s, get));
    TEST_ASSERT_EQUAL_MEMORY(&w, &s, sizeof(s));
  }
  TEST_ASSERT_FALSE(dec.decode(s, get));
  bridge::TrackCodec cut(every);  // a file that stops halfway: an end, never a wrong sample
  d.pop_back();
  at = 0;
  size_t n = 0;
  while (cut.decode(s, get)) n++;
  TEST_ASSERT_EQUAL(v.size() - 1, n);
  return d.size() + 1;
}

static void test_track_codec() {
  std::vector<bridge::TrackSample> v;
  for (int i = 0; i < 720; i++)  // an hour: steps of speed and incline, a wandering heart rate, distance in 10 m
    v.push_back({(uint16_t)(i * 5 + (i % 50 == 0)), (uint32_t)(i * 15 / 10 * 10), (uint16_t)(i / 60 % 2 ? 1120 : 1100),
                 (uint8_t)(120 + i / 20 + i % 3), (int8_t)(i / 90 % 4)});
  size_t n = trackRoundTrip(v, 5);
  TEST_ASSERT_TRUE(n < 720 * 3);
  srand(1);
  v.clear();
  for (int i = 0; i < 5000; i++)  // anything goes
    v.push_back({(uint16_t)rand(), (uint32_t)rand() * 3u, (uint16_t)rand(), (uint8_t)rand(), (int8_t)rand()});
  v.push_back({65535, 0xFFFFFFFFu, 65535, 255, -128});
  v.push_back({0, 0, 0, 0, 127});
  trackRoundTrip(v, 40);
}

// The dates and speeds in the TCX file, written by hand for speed: the same as the C library makes them.
void test_tcx_numbers() {
  uint32_t e = 0;
  for (int i = 0; i < 20000; i++, e += 214661) {  // every 2.5 days, 1970 to 2106
    time_t t = (time_t)e;
    struct tm tmv;
    char want[24];
    strftime(want, sizeof(want), "%Y-%m-%dT%H:%M:%SZ", gmtime_r(&t, &tmv));
    if (isoUtc(e) != want) TEST_FAIL_MESSAGE(want);
  }
  TcxLap lap;
  char got[kTcxPointMax], want[32];
  for (unsigned v = 0; v < 65536; v++) {
    TcxPoint p;
    p.speed100 = (uint16_t)v;
    TEST_ASSERT_TRUE(tcxPoint(lap, p, got) > 0);
    snprintf(want, sizeof(want), "<ns3:Speed>%.3f<", v / 360.0);
    if (!strstr(got, want)) TEST_FAIL_MESSAGE(want);
  }
  TcxPoint big;  // the longest one still fits
  big.t = big.speed100 = 65535;
  big.hr = 255;
  big.distM = 4e8;
  TEST_ASSERT_TRUE(tcxPoint(lap, big, got) > 0);
}

static std::string text(const char* fmt, std::initializer_list<Arg> a) {
  std::string s;
  format([](void* c, const char* p, size_t n) { ((std::string*)c)->append(p, n); }, &s, fmt, a);
  return s;
}

void test_text() {
  uint8_t u8 = 200;
  int8_t i8 = -5;
  std::string name = "a\"b\\c\nd";
  TEST_ASSERT_EQUAL_STRING("{\"a\":200,\"b\":-5,\"c\":true,\"d\":false,\"e\":null}",
                           text("{\"a\":%,\"b\":%,\"c\":%,\"d\":%,\"e\":%}", {u8, i8, true, false, nullptr}).c_str());
  TEST_ASSERT_EQUAL_STRING("\"a\\\"b\\\\cd\" 12 %3", text("\"%\" % %%", {esc(name), "12", "%", 3}).c_str());
  TEST_ASSERT_EQUAL_STRING("a\"b\\c\nd", text("%", {name}).c_str());
  TEST_ASSERT_EQUAL_STRING("2.00 -1.5 7 0.0 0 12345.679", text("% % % % % %", {{1.999, 2}, {-1.46, 1}, {6.5, 0}, {0.0, 1}, {0, 0}, {12345.6789, 3}}).c_str());
  TEST_ASSERT_EQUAL_STRING("8.3 nan inf", text("% % %", {{8.25, 1}, {0.0 / 0.0, 1}, {1e300, 1}}).c_str());
  TEST_ASSERT_EQUAL_STRING("4294967295 -2147483648 0", text("% % %", {4294967295u, -2147483647 - 1, 0}).c_str());
  TEST_ASSERT_EQUAL_STRING("only 1  left", text("only % % left", {1}).c_str());  // too few values: empty, no garbage
  TEST_ASSERT_EQUAL_STRING("", text("", {}).c_str());
  TEST_ASSERT_EQUAL_STRING("", text("%", {""}).c_str());
}

void test_adv_reader() {
  // flags, 16-bit services, padding, then the scan response: name, service data; and a cut-off field at the end
  const uint8_t a[] = {2, 1, 6, 5, 3, 0x26, 0x18, 0xF0, 0xFF, 0, 0, 5, 9, 'T', 'R', '2', '0', 4, 0x16, 0x26, 0x18, 1, 9, 0xFF, 1};
  AdvReader r(a, sizeof(a));
  AdvField f;
  TEST_ASSERT_TRUE(r.next(f));
  TEST_ASSERT_EQUAL(1, f.type);
  TEST_ASSERT_EQUAL(1, f.len);
  TEST_ASSERT_TRUE(r.next(f));
  TEST_ASSERT_EQUAL(2, advUuidSize(f.type));
  TEST_ASSERT_EQUAL(4, f.len);
  TEST_ASSERT_EQUAL(0xF0, f.data[2]);
  TEST_ASSERT_TRUE(r.next(f));
  TEST_ASSERT_TRUE(advIsName(f.type));
  TEST_ASSERT_EQUAL_STRING_LEN("TR20", (const char*)f.data, 4);
  TEST_ASSERT_TRUE(r.next(f));
  TEST_ASSERT_EQUAL(2, advServiceDataSize(f.type));
  TEST_ASSERT_FALSE(r.next(f));
  AdvReader none(a, 0);
  TEST_ASSERT_FALSE(none.next(f));
  for (size_t n = 0; n <= sizeof(a); n++) {  // never past the end, wherever it is cut
    AdvReader c(a, n);
    while (c.next(f)) TEST_ASSERT_TRUE(f.data + f.len <= a + n);
  }
}

// Weekly on Sunday night; a bridge that is off then makes up for it once it is left alone. Never twice a day.
void test_update_check_due() {
  using bridge::updateCheckDue;
  bridge::UpdateClock c;
  const uint32_t day = 86400;
  c.now = 1800000000;
  c.weekday = 0, c.hour = 3, c.minute = 35;
  c.checked = c.now - 7 * day;
  TEST_ASSERT_TRUE(updateCheckDue(c));
  c.tried = c.now - 60;  // a minute ago, it failed
  TEST_ASSERT_FALSE(updateCheckDue(c));
  c.tried = c.now - 7 * day;
  TEST_ASSERT_TRUE(updateCheckDue(c));
  c.minute = 20;
  TEST_ASSERT_FALSE(updateCheckDue(c));
  c.weekday = 3, c.hour = 19;  // some evening
  c.quietS = 100000;
  c.checked = c.now - 7 * day;
  TEST_ASSERT_FALSE(updateCheckDue(c));
  c.checked = c.now - 9 * day;
  TEST_ASSERT_TRUE(updateCheckDue(c));
  c.quietS = 120;
  TEST_ASSERT_FALSE(updateCheckDue(c));
  c.quietS = 200;
  TEST_ASSERT_TRUE(updateCheckDue(c));
  c.treadmillOn = true;  // somebody may be about to start
  TEST_ASSERT_FALSE(updateCheckDue(c));
  c.quietS = 1000;
  TEST_ASSERT_TRUE(updateCheckDue(c));
  c.tried = c.now - 3600;
  TEST_ASSERT_FALSE(updateCheckDue(c));
  c.checked = c.tried = 0;  // a new bridge
  TEST_ASSERT_FALSE(updateCheckDue(c));
  c.quietS = 2000;
  TEST_ASSERT_TRUE(updateCheckDue(c));
}

// The TR200i: flags, manufacturer data, services FFF0 + 1826, service data, name.
static const uint8_t kTr200i[] = {0x02, 0x01, 0x06, 0x0D, 0xFF, 0x5E, 0x04, 0x6D, 0x00, 0x01, 0x02, 0x03, 0x04, 0x00, 0x00, 0x00, 0xE0,
                                  0x05, 0x03, 0xF0, 0xFF, 0x26, 0x18, 0x06, 0x16, 0x26, 0x18, 0x01, 0x01, 0x00,
                                  0x07, 0x09, 'T', 'R', '2', '0', '0', 'i'};
static bool has(const uint8_t* p, size_t n, std::initializer_list<uint8_t> want) {
  std::string a((const char*)p, n), b((const char*)want.begin(), want.size());
  return a.find(b) != std::string::npos;
}
static void wellFormed(const uint8_t* p, size_t n) {
  size_t i = 0;
  while (i < n) {
    TEST_ASSERT_GREATER_THAN(0, p[i]);
    i += 1 + p[i];
  }
  TEST_ASSERT_EQUAL_UINT(n, i);
  TEST_ASSERT_LESS_OR_EQUAL(31, n);
}

void test_advert_without_footpod() {
  const bridge::Advert a = bridge::buildAdvert(kTr200i, sizeof(kTr200i), false);
  TEST_ASSERT_EQUAL_UINT(30, a.mainLen);  // as it is, only without the name
  TEST_ASSERT_EQUAL_MEMORY(kTr200i, a.main, 30);
  TEST_ASSERT_EQUAL_UINT(0, a.scanLen);
  TEST_ASSERT_EQUAL_UINT(29, a.nameRoom());
}

void test_advert_with_footpod() {
  const bridge::Advert a = bridge::buildAdvert(kTr200i, sizeof(kTr200i), true);
  wellFormed(a.main, a.mainLen);
  wellFormed(a.scan, a.scanLen);
  TEST_ASSERT_TRUE(a.footpodInMain);
  TEST_ASSERT_TRUE(has(a.main, a.mainLen, {0x07, 0x03, 0xF0, 0xFF, 0x26, 0x18, 0x14, 0x18}));  // one list
  TEST_ASSERT_TRUE(has(a.main, a.mainLen, {0x03, 0x19, 0x40, 0x04}));
  TEST_ASSERT_TRUE(has(a.main, a.mainLen, {0x0D, 0xFF, 0x5E, 0x04}));
  TEST_ASSERT_TRUE(has(a.scan, a.scanLen, {0x06, 0x16, 0x26, 0x18, 0x01, 0x01, 0x00}));
  TEST_ASSERT_GREATER_OR_EQUAL(20, a.nameRoom());
}

void test_advert_of_other_treadmills() {
  const uint8_t flags[] = {0x02, 0x01, 0x06};  // nothing else: FTMS is added
  bridge::Advert a = bridge::buildAdvert(flags, sizeof(flags), true);
  TEST_ASSERT_TRUE(has(a.main, a.mainLen, {0x03, 0x03, 0x14, 0x18}));
  TEST_ASSERT_TRUE(has(a.scan, a.scanLen, {0x03, 0x03, 0x26, 0x18}));
  uint8_t full[31] = {0x02, 0x01, 0x06, 0x1B, 0xFF};  // full of manufacturer data: only the scan response is left
  a = bridge::buildAdvert(full, sizeof(full), true);
  TEST_ASSERT_FALSE(a.footpodInMain);
  TEST_ASSERT_EQUAL_MEMORY(full, a.main, 31);
  TEST_ASSERT_TRUE(has(a.scan, a.scanLen, {0x26, 0x18, 0x14, 0x18}));
  wellFormed(a.scan, a.scanLen);
  // whatever a treadmill sends: two well-formed parts
  uint32_t seed = 1;
  for (int k = 0; k < 20000; k++) {
    uint8_t raw[62];
    for (uint8_t& b : raw) seed = seed * 1103515245 + 12345, b = (seed >> 16) % (k % 3 ? 9 : 256);
    a = bridge::buildAdvert(raw, 1 + k % sizeof(raw), k & 1);
    wellFormed(a.main, a.mainLen);
    wellFormed(a.scan, a.scanLen);
  }
}

void test_tcx_altitude_and_fit_ascent() {
  TcxLap lap;
  lap.start = 1797184558;
  lap.timeS = 600;
  lap.distM = 1500;
  lap.maxSpeed100 = 1000;
  lap.kcal = 90;
  lap.steps = 1800;
  lap.ascentM = 90;
  lap.avgHr = 130;
  lap.maxHr = 150;

  TcxPoint p;
  p.t = 300;
  p.distM = 750;
  p.altM = 45.2;
  p.hasAlt = true;
  p.speed100 = 900;
  char buf[kTcxPointMax];
  std::string s(buf, tcxPoint(lap, p, buf));
  const char* tPos = strstr(s.c_str(), "</Time>");
  const char* aPos = strstr(s.c_str(), "<AltitudeMeters>45.2</AltitudeMeters>");
  const char* dPos = strstr(s.c_str(), "<DistanceMeters>");
  TEST_ASSERT_NOT_NULL(tPos);
  TEST_ASSERT_NOT_NULL(aPos);
  TEST_ASSERT_NOT_NULL(dPos);
  TEST_ASSERT_TRUE(tPos < aPos && aPos < dPos);  // strict TCX v2 XSD ordering

  p.hasAlt = false;
  s.assign(buf, tcxPoint(lap, p, buf));
  TEST_ASSERT_NULL(strstr(s.c_str(), "AltitudeMeters"));

  std::vector<uint8_t> b;
  FitWriter w([&](const uint8_t* ptr, size_t n) { b.insert(b.end(), ptr, ptr + n); }, lap, false, 3, 3600);
  for (uint32_t i = 0; i < 3; i++) {
    TcxPoint q;
    q.t = i * 300;
    q.distM = i * 750.0;
    q.altM = i * 45.0;
    q.hasAlt = true;
    q.speed100 = 900;
    w.point(q, 6);
  }
  w.finish();
  TEST_ASSERT_EQUAL_UINT32(FitWriter::fileSize(3), b.size());
  std::vector<FitMsg> m;
  TEST_ASSERT_TRUE(fitDecode(b, m));
  // RECORD (index 2,3,4): altitude field 2 = (m + 500) * 5
  TEST_ASSERT_EQUAL_UINT32(2500, fitField(m[2], 2));  // 0 m
  TEST_ASSERT_EQUAL_UINT32(2725, fitField(m[3], 2));  // 45 m
  TEST_ASSERT_EQUAL_UINT32(2950, fitField(m[4], 2));  // 90 m
  // LAP (index 6): total_ascent field 21
  TEST_ASSERT_EQUAL(19, m[6].global);
  TEST_ASSERT_EQUAL_UINT32(90, fitField(m[6], 21));
  // SESSION (index 7): total_ascent field 22
  TEST_ASSERT_EQUAL(18, m[7].global);
  TEST_ASSERT_EQUAL_UINT32(90, fitField(m[7], 22));

  // workoutText / workoutJson include elevation when ascentM > 0
  TEST_ASSERT_NOT_NULL(strstr(workoutText(lap, false).c_str(), "\xE2\x86\x91 90 m"));
  TEST_ASSERT_NOT_NULL(strstr(workoutJson(lap, false, "2026-12-13T18:55:58+01:00", "Bridge", "http://192.0.2.5").c_str(),
                              "\"elevation_m\":90"));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_json_value);
  RUN_TEST(test_json_backup_roundtrip_shape);
  RUN_TEST(test_json_array_objects);
  RUN_TEST(test_version_compare);
  RUN_TEST(test_pick_stable);
  RUN_TEST(test_pick_beta);
  RUN_TEST(test_pick_newest_only);
  RUN_TEST(test_pick_prefers_release_with_asset);
  RUN_TEST(test_pick_only_github);
  RUN_TEST(test_iso_utc);
  RUN_TEST(test_tcx);
  RUN_TEST(test_fit);
  RUN_TEST(test_tcx_altitude_and_fit_ascent);
  RUN_TEST(test_workout_text);
  RUN_TEST(test_rsc_measurement);
  RUN_TEST(test_cadence);
  RUN_TEST(test_strava_code);
  RUN_TEST(test_strava_misc);
  RUN_TEST(test_line_ring);
  RUN_TEST(test_line_ring_restart);
  RUN_TEST(test_track_codec);
  RUN_TEST(test_tcx_numbers);
  RUN_TEST(test_text);
  RUN_TEST(test_adv_reader);
  RUN_TEST(test_update_check_due);
  RUN_TEST(test_advert_without_footpod);
  RUN_TEST(test_advert_with_footpod);
  RUN_TEST(test_advert_of_other_treadmills);
  return UNITY_END();
}
