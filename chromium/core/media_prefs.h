// Chromium-edition media and DRM preferences, stored in media.json inside the
// profile folder (separate from settings.json so the Mac spec fixtures stay
// untouched). Privacy-safe defaults: DRM and on-demand codec downloads are off
// until the user opts in.
#ifndef BIRCH_CORE_MEDIA_PREFS_H_
#define BIRCH_CORE_MEDIA_PREFS_H_

#include <string>

namespace birch::core {

struct MediaPrefs {
  // Settings -> Websites -> "Play DRM-controlled content" (Widevine EME).
  // Off by default so Aureo never loads proprietary CDM binaries or contacts
  // component update servers unless the user enables DRM playback.
  bool play_drm_content = false;
  // Opt-in for Cisco's royalty-covered OpenH264 binary download (WebRTC /
  // fallback). Off by default to keep zero unsolicited background downloads.
  bool openh264_download = false;
};

inline constexpr const char kMediaPrefsFileName[] = "media.json";

bool DecodeMediaPrefs(const std::string& text, MediaPrefs* out);
std::string EncodeMediaPrefs(const MediaPrefs& prefs);
MediaPrefs LoadMediaPrefs(const std::string& profile_dir);
bool SaveMediaPrefs(const std::string& profile_dir, const MediaPrefs& prefs);

}  // namespace birch::core

#endif  // BIRCH_CORE_MEDIA_PREFS_H_
