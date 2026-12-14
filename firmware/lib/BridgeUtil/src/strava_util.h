#pragma once
// Helpers for the Strava upload (pure C++, unit-tested on the laptop).
#include <stdint.h>

#include <string>

#include "tcx.h"

namespace bridge {

// What the user pasted after approving at Strava: the whole address of the page Strava sent the browser to
// (…?state=…&code=…&scope=…), or only the code. False with an error when it holds no code (or Strava's error).
bool stravaCodeFrom(const std::string& in, std::string& code, std::string& state, std::string& scope, std::string& error);

// Value of a query parameter in a URL or query string ("" if missing). Decodes %XX and '+'.
std::string queryParam(const std::string& url, const char* key);

std::string urlEncode(const std::string& s);

// Strava's upload error for a workout it already has: "… duplicate of <a href='/activities/123'>…" -> 123, else 0.
uint64_t stravaDuplicateId(const std::string& error);

// multipart/form-data pieces
std::string multipartField(const std::string& boundary, const char* name, const std::string& value);
std::string multipartFileHead(const std::string& boundary, const char* name, const std::string& filename, const char* type);
std::string multipartEnd(const std::string& boundary);

// "Walk" below 7 km/h average, else "Run"
const char* stravaSportType(float avgKmh);

// h:mm:ss (or m:ss under an hour)
std::string fmtDuration(uint32_t s);
// "Treadmill run: 10.07 km in 1:00:46 · 9.9 km/h · 6:02 /km · 650 kcal · ♥ 142"
std::string workoutText(const TcxLap& lap, bool walk);
// JSON summary for the webhook. startIso = local time with offset; baseUrl = http://<bridge> (for the file links)
std::string workoutJson(const TcxLap& lap, bool walk, const std::string& startIso, const std::string& bridgeName,
                        const std::string& baseUrl);
// "host" of http(s)://host[:port]/path
std::string urlHost(const std::string& url);

}  // namespace bridge
