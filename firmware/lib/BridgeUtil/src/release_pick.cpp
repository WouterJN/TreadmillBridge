#include "release_pick.h"

#include "bridge_json.h"
#include "version.h"

namespace bridge {

static bool endsWith(const std::string& s, const std::string& end) {
  return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

// The browser_download_url of the asset named name inside the release object [b, e). Only a release file on GitHub
// itself: the bridge installs what it downloads.
static std::string findAsset(const std::string& json, size_t b, size_t e, const char* name) {
  std::string want = std::string("/") + name;
  const std::string key = "\"browser_download_url\"";
  for (size_t p = json.find(key, b); p != std::string::npos && p < e; p = json.find(key, p + 1)) {
    size_t q = json.find('"', json.find(':', p + key.size()) + 1);
    size_t r = json.find('"', q + 1);
    if (q == std::string::npos || r == std::string::npos || r > e) break;
    std::string url = json.substr(q + 1, r - q - 1);
    if (endsWith(url, want) && url.rfind("https://github.com/", 0) == 0 && url.find("/releases/download/") != std::string::npos)
      return url;
  }
  return "";
}

bool pickRelease(const std::string& json, bool beta, const char* assetName, Release& out) {
  bool found = false, foundWithAsset = false;
  for (auto& o : jsonArrayObjects(json)) {
    std::string tag, draft, pre, page;
    if (!jsonTopLevel(json, o.first, o.second, "tag_name", tag) || tag.empty()) continue;
    if (jsonTopLevel(json, o.first, o.second, "draft", draft) && draft == "true") continue;
    bool isPre = jsonTopLevel(json, o.first, o.second, "prerelease", pre) && pre == "true";
    if (versionIsPrerelease(tag)) isPre = true;
    if (isPre && !beta) continue;
    Release r;
    r.version = (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
    jsonTopLevel(json, o.first, o.second, "html_url", r.page);
    r.asset = findAsset(json, o.first, o.second, assetName);
    r.prerelease = isPre;
    bool hasAsset = !r.asset.empty();
    if (foundWithAsset && !hasAsset) continue;
    if (!found || (hasAsset && !foundWithAsset) || versionCompare(r.version, out.version) > 0) {
      out = r;
      found = true;
      foundWithAsset = foundWithAsset || hasAsset;
    }
  }
  return found;
}

}  // namespace bridge
