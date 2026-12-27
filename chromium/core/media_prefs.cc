#include "core/media_prefs.h"

#include "core/codec.h"
#include "core/json.h"

namespace birch::core {

bool DecodeMediaPrefs(const std::string& text, MediaPrefs* out) {
  if (!out) return false;
  Json v;
  if (!ParseJson(text, &v) || !v.is_object()) return false;
  MediaPrefs p;
  if (auto it = v.find("playDrmContent"); it != v.end() && !it->is_null()) {
    if (!it->is_boolean()) return false;
    p.play_drm_content = it->get<bool>();
  }
  if (auto it = v.find("openh264Download"); it != v.end() && !it->is_null()) {
    if (!it->is_boolean()) return false;
    p.openh264_download = it->get<bool>();
  }
  *out = p;
  return true;
}

std::string EncodeMediaPrefs(const MediaPrefs& prefs) {
  Json o = Json::object();
  o["openh264Download"] = prefs.openh264_download;
  o["playDrmContent"] = prefs.play_drm_content;
  return DumpJson(o);
}

MediaPrefs LoadMediaPrefs(const std::string& profile_dir) {
  MediaPrefs prefs;
  if (profile_dir.empty()) return prefs;
  std::string text;
  if (ReadFileUtf8Path(JoinPath(profile_dir, kMediaPrefsFileName), &text)) {
    DecodeMediaPrefs(text, &prefs);
  }
  return prefs;
}

bool SaveMediaPrefs(const std::string& profile_dir, const MediaPrefs& prefs) {
  if (profile_dir.empty()) return false;
  return MakeDirectories(profile_dir) &&
         WriteFileAtomic(JoinPath(profile_dir, kMediaPrefsFileName),
                         EncodeMediaPrefs(prefs));
}

}  // namespace birch::core
