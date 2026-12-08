#pragma once
// Picks the release to offer from the GitHub API answer to GET /repos/<repo>/releases (a JSON array).
#include <string>

namespace bridge {

struct Release {
  std::string version;     // without the leading "v"
  std::string page;        // html_url of the release
  std::string asset;       // download URL of the asset, "" if the release does not have it
  bool prerelease = false;
};

// The highest version that is not a draft, with the asset named assetName; pre-releases only when beta is true.
// A release without the asset is only returned when no release has it (so the user still sees that it exists).
// False when the list has no usable release.
bool pickRelease(const std::string& json, bool beta, const char* assetName, Release& out);

}  // namespace bridge
