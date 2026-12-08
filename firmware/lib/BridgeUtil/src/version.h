#pragma once
// Firmware versions: "0.15.0", "v0.15.0", "0.16.0-beta.1". A pre-release is lower than its release
// (0.16.0-beta.1 < 0.16.0-beta.2 < 0.16.0-rc.1 < 0.16.0), as in semantic versioning.
#include <string>

namespace bridge {

// <0 if a < b, 0 if equal, >0 if a > b.
int versionCompare(const std::string& a, const std::string& b);
bool versionIsPrerelease(const std::string& v);

}  // namespace bridge
