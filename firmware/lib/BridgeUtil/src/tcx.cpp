#include "tcx.h"

#include <stdio.h>

namespace bridge {

// Written out by hand: this runs for every sample, and strftime is slow on the ESP32.
static char* two(char* p, unsigned v) {
  *p++ = (char)('0' + v / 10);
  *p++ = (char)('0' + v % 10);
  return p;
}

static char* iso(char* p, uint32_t epoch) {  // 20 characters
  uint32_t sec = epoch % 86400, z = epoch / 86400 + 719468;  // days since 0000-03-01
  uint32_t era = z / 146097, doe = z - era * 146097;
  uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  uint32_t day = doy - (153 * mp + 2) / 5 + 1, month = mp < 10 ? mp + 3 : mp - 9;
  uint32_t year = yoe + era * 400 + (month <= 2 ? 1 : 0);
  p = two(two(p, year / 100), year % 100);
  *p++ = '-';
  p = two(p, month);
  *p++ = '-';
  p = two(p, day);
  *p++ = 'T';
  p = two(p, sec / 3600);
  *p++ = ':';
  p = two(p, sec / 60 % 60);
  *p++ = ':';
  p = two(p, sec % 60);
  *p++ = 'Z';
  return p;
}

std::string isoUtc(uint32_t epoch) {
  char b[20];
  return std::string(b, iso(b, epoch));
}

static std::string num(uint32_t v) { return std::to_string(v); }

static uint32_t mmps(uint16_t speed100) { return (speed100 * 50u + 9) / 18; }  // km/h * 100 -> mm/s, rounded

static std::string mps(uint16_t speed100) {  // ... as m/s with 3 decimals
  char b[16];
  uint32_t v = mmps(speed100);
  snprintf(b, sizeof(b), "%u.%03u", (unsigned)(v / 1000), (unsigned)(v % 1000));
  return b;
}

std::string tcxHead(const TcxLap& lap) {
  std::string t0 = isoUtc(lap.start);
  std::string o =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<TrainingCenterDatabase xmlns=\"http://www.garmin.com/xmlschemas/TrainingCenterDatabase/v2\" "
      "xmlns:ns3=\"http://www.garmin.com/xmlschemas/ActivityExtension/v2\">\n"
      "<Activities><Activity Sport=\"Running\"><Id>" + t0 + "</Id>\n<Lap StartTime=\"" + t0 + "\">"
      "<TotalTimeSeconds>" + num(lap.timeS) + "</TotalTimeSeconds><DistanceMeters>" + num(lap.distM) +
      "</DistanceMeters><MaximumSpeed>" + mps(lap.maxSpeed100) + "</MaximumSpeed><Calories>" +
      num(lap.kcal > 65535 ? 65535 : lap.kcal) + "</Calories>";
  if (lap.avgHr)
    o += "<AverageHeartRateBpm><Value>" + num(lap.avgHr) + "</Value></AverageHeartRateBpm>"
         "<MaximumHeartRateBpm><Value>" + num(lap.maxHr) + "</Value></MaximumHeartRateBpm>";
  o += "<Intensity>Active</Intensity><TriggerMethod>Manual</TriggerMethod>\n<Track>\n";
  return o;
}

size_t tcxPoint(const TcxLap& lap, const TcxPoint& p, char* out) {
  char t[21], alt[48] = "", hr[56] = "";
  *iso(t, lap.start + p.t) = 0;
  if (p.hasAlt) {
    uint32_t am = (uint32_t)((p.altM > 0 ? p.altM : 0) * 10 + 0.5);
    snprintf(alt, sizeof(alt), "<AltitudeMeters>%u.%u</AltitudeMeters>", (unsigned)(am / 10), (unsigned)(am % 10));
  }
  if (p.hr) snprintf(hr, sizeof(hr), "<HeartRateBpm><Value>%u</Value></HeartRateBpm>", p.hr);
  uint32_t dm = (uint32_t)(p.distM * 10 + 0.5), v = mmps(p.speed100);
  int n = snprintf(out, kTcxPointMax,
                   "<Trackpoint><Time>%s</Time>%s<DistanceMeters>%u.%u</DistanceMeters>%s<Extensions><ns3:TPX><ns3:Speed>%u.%03u"
                   "</ns3:Speed></ns3:TPX></Extensions></Trackpoint>\n",
                   t, alt, (unsigned)(dm / 10), (unsigned)(dm % 10), hr, (unsigned)(v / 1000), (unsigned)(v % 1000));
  return n > 0 && n < (int)kTcxPointMax ? (size_t)n : 0;
}

std::string tcxTail(const TcxLap& lap) {
  return "</Track>\n<Notes>Treadmill Bridge: " + num(lap.steps) + " steps</Notes></Lap>\n"
         "<Creator xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" xsi:type=\"Device_t\"><Name>Treadmill Bridge</Name>"
         "<UnitId>0</UnitId><ProductID>0</ProductID><Version><VersionMajor>0</VersionMajor><VersionMinor>0</VersionMinor>"
         "</Version></Creator></Activity></Activities>\n</TrainingCenterDatabase>\n";
}

}  // namespace bridge
