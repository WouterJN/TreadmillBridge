// Run on the laptop: pio test -e native
#include <string.h>
#include <unity.h>

#include "bridge_json.h"
#include "release_pick.h"
#include "rsc.h"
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
  TEST_ASSERT_NOT_NULL(strstr(a.c_str(), "<Time>2026-12-08T10:20:09Z</Time><DistanceMeters>98</DistanceMeters>"));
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
  RUN_TEST(test_rsc_measurement);
  RUN_TEST(test_cadence);
  return UNITY_END();
}
