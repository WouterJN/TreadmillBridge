// Run on the laptop: pio test -e native
#include <string.h>

#include <array>
#include <vector>
#include <unity.h>

#include "bridge_json.h"
#include "fit.h"
#include "release_pick.h"
#include "rsc.h"
#include "strava_util.h"
#include "tcx.h"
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

void test_pick_prefers_release_with_asset() {
  const char* j = R"([{"tag_name":"v0.20.0","assets":[]},
    {"tag_name":"v0.19.0","assets":[{"browser_download_url":"https://x/v0.19.0/treadmill-bridge-ota.bin"}]}])";
  Release r;
  TEST_ASSERT_TRUE(pickRelease(j, false, "treadmill-bridge-ota.bin", r));
  TEST_ASSERT_EQUAL_STRING("0.19.0", r.version.c_str());
  // only releases without the asset: still reported (so the page can say so)
  TEST_ASSERT_TRUE(pickRelease(R"([{"tag_name":"v0.20.0","assets":[]}])", false, "treadmill-bridge-ota.bin", r));
  TEST_ASSERT_EQUAL_STRING("0.20.0", r.version.c_str());
  TEST_ASSERT_EQUAL(0, r.asset.size());
  TEST_ASSERT_FALSE(pickRelease("[]", true, "treadmill-bridge-ota.bin", r));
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
  std::string a = tcxPoint(lap, p);
  TEST_ASSERT_NOT_NULL(strstr(a.c_str(), "<Time>2026-12-08T10:20:09Z</Time><DistanceMeters>98.0</DistanceMeters>"));
  TEST_ASSERT_NULL(strstr(a.c_str(), "HeartRateBpm"));  // no heart rate in this sample
  TEST_ASSERT_NOT_NULL(strstr(a.c_str(), "<ns3:Speed>1.500</ns3:Speed>"));
  p.hr = 131;
  TEST_ASSERT_NOT_NULL(strstr(tcxPoint(lap, p).c_str(), "<HeartRateBpm><Value>131</Value></HeartRateBpm>"));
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

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_json_value);
  RUN_TEST(test_json_backup_roundtrip_shape);
  RUN_TEST(test_json_array_objects);
  RUN_TEST(test_version_compare);
  RUN_TEST(test_pick_stable);
  RUN_TEST(test_pick_beta);
  RUN_TEST(test_pick_prefers_release_with_asset);
  RUN_TEST(test_iso_utc);
  RUN_TEST(test_tcx);
  RUN_TEST(test_fit);
  RUN_TEST(test_workout_text);
  RUN_TEST(test_rsc_measurement);
  RUN_TEST(test_cadence);
  RUN_TEST(test_strava_code);
  RUN_TEST(test_strava_misc);
  return UNITY_END();
}
