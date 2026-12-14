#include "tcx.h"

#include <stdio.h>
#include <time.h>

namespace bridge {

std::string isoUtc(uint32_t epoch) {
  time_t t = epoch;
  struct tm tmv;
  gmtime_r(&t, &tmv);
  char b[24];
  strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", &tmv);
  return b;
}

static std::string num(uint32_t v) { return std::to_string(v); }

static std::string mps(uint16_t speed100) {  // km/h * 100 -> m/s with 3 decimals
  char b[16];
  snprintf(b, sizeof(b), "%.3f", speed100 / 360.0);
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

std::string tcxPoint(const TcxLap& lap, const TcxPoint& p) {
  char d[24];
  snprintf(d, sizeof(d), "%.1f", p.distM);
  std::string o = "<Trackpoint><Time>" + isoUtc(lap.start + p.t) + "</Time><DistanceMeters>" + d +
                  "</DistanceMeters>";
  if (p.hr) o += "<HeartRateBpm><Value>" + num(p.hr) + "</Value></HeartRateBpm>";
  o += "<Extensions><ns3:TPX><ns3:Speed>" + mps(p.speed100) + "</ns3:Speed></ns3:TPX></Extensions></Trackpoint>\n";
  return o;
}

std::string tcxTail(const TcxLap& lap) {
  return "</Track>\n<Notes>Treadmill Bridge: " + num(lap.steps) + " steps</Notes></Lap>\n"
         "<Creator xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" xsi:type=\"Device_t\"><Name>Treadmill Bridge</Name>"
         "<UnitId>0</UnitId><ProductID>0</ProductID><Version><VersionMajor>0</VersionMajor><VersionMinor>0</VersionMinor>"
         "</Version></Creator></Activity></Activities>\n</TrainingCenterDatabase>\n";
}

}  // namespace bridge
