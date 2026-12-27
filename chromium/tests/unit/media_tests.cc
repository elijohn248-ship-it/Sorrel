// Unit tests for core/media_prefs and core/widevine (no CEF required).
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/codec.h"
#include "core/json.h"
#include "core/media_prefs.h"
#include "core/widevine.h"

namespace {

int g_checks = 0;
int g_failed = 0;

void Check(const std::string& what, bool ok) {
  ++g_checks;
  if (!ok) ++g_failed;
  std::printf("media-tests: %s -> %s\n", what.c_str(), ok ? "PASS" : "FAIL");
}

std::string MakeTempDir(const std::string& tag) {
  std::string dir = birch::core::JoinPath(
      std::filesystem::temp_directory_path().string(),
      "birch-media-test-" + tag + "-" + birch::core::NewUuid());
  birch::core::MakeDirectories(dir);
  return dir;
}

std::string FakePlatformLibRelative() {
#if defined(_WIN32)
#if defined(_M_ARM64) || defined(__aarch64__)
  return "_platform_specific/win_arm64/widevinecdm.dll";
#else
  return "_platform_specific/win_x64/widevinecdm.dll";
#endif
#elif defined(__linux__)
#if defined(__aarch64__)
  return "_platform_specific/linux_arm64/libwidevinecdm.so";
#else
  return "_platform_specific/linux_x64/libwidevinecdm.so";
#endif
#else
  return "";
#endif
}

void CreateFakeWidevine(const std::string& dir, const std::string& version) {
  birch::core::MakeDirectories(dir);
  birch::core::WriteFileAtomic(
      birch::core::JoinPath(dir, "manifest.json"),
      "{\"name\":\"WidevineCdm\",\"version\":\"" + version + "\"}");
  const std::string rel = FakePlatformLibRelative();
  if (!rel.empty()) {
    const std::string full = birch::core::JoinPath(dir, rel);
    std::filesystem::create_directories(
        std::filesystem::path(full).parent_path());
    birch::core::WriteFileAtomic(full, "FAKE-CDM-BINARY");
  }
}

}  // namespace

int main() {
  using namespace birch::core;

  // 1. MediaPrefs defaults & round-trip.
  {
    MediaPrefs def;
    Check("default play_drm_content is false", !def.play_drm_content);
    Check("default openh264_download is false", !def.openh264_download);

    MediaPrefs p;
    p.play_drm_content = true;
    p.openh264_download = true;
    const std::string encoded = EncodeMediaPrefs(p);
    MediaPrefs decoded;
    Check("round-trip decode succeeds", DecodeMediaPrefs(encoded, &decoded));
    Check("round-trip play_drm_content preserved", decoded.play_drm_content);
    Check("round-trip openh264_download preserved", decoded.openh264_download);

    MediaPrefs bad;
    Check("rejects invalid JSON", !DecodeMediaPrefs("{bad", &bad));
    Check("rejects wrong type for playDrmContent",
          !DecodeMediaPrefs("{\"playDrmContent\":\"yes\"}", &bad));

    const std::string tmp = MakeTempDir("prefs");
    MediaPrefs missing = LoadMediaPrefs(tmp);
    Check("missing media.json yields privacy-safe defaults",
          !missing.play_drm_content && !missing.openh264_download);
    Check("SaveMediaPrefs succeeds", SaveMediaPrefs(tmp, p));
    MediaPrefs reloaded = LoadMediaPrefs(tmp);
    Check("LoadMediaPrefs reads saved state",
          reloaded.play_drm_content && reloaded.openh264_download);
    std::filesystem::remove_all(tmp);
  }

  // 2. Numeric version comparison.
  {
    Check("version 4.10.2830.0 > 4.10.2710.0",
          CompareNumericVersions("4.10.2830.0", "4.10.2710.0") > 0);
    Check("version 4.10.9.0 < 4.10.10.0",
          CompareNumericVersions("4.10.9.0", "4.10.10.0") < 0);
    Check("version equality",
          CompareNumericVersions("4.10.2830.0", "4.10.2830.0") == 0);
  }

  // 3. Widevine CDM validation, versioned discovery, and Linux hint file.
  if (!FakePlatformLibRelative().empty()) {
    const std::string tmp = MakeTempDir("widevine");
    const std::string root_cache = JoinPath(tmp, "Chromium");
    const std::string override_dir = JoinPath(tmp, "override-cdm");
    const std::string empty_dir = JoinPath(tmp, "empty-cdm");
    MakeDirectories(empty_dir);

    WidevineCdmInfo info;
    Check("empty dir rejected", !ValidateWidevineDir(empty_dir, &info));

    CreateFakeWidevine(override_dir, "4.10.2830.0");
    Check("valid Widevine dir accepted",
          ValidateWidevineDir(override_dir, &info));
    Check("version parsed from manifest.json", info.version == "4.10.2830.0");

    // Versioned profile WidevineCdm folder picks highest version.
    const std::string prof_wv = JoinPath(root_cache, "WidevineCdm");
    CreateFakeWidevine(JoinPath(prof_wv, "4.10.2710.0"), "4.10.2710.0");
    CreateFakeWidevine(JoinPath(prof_wv, "4.10.2891.0"), "4.10.2891.0");

    WidevineCdmInfo from_profile = DiscoverWidevineCdm(root_cache);
    Check("profile discovery finds highest version",
          from_profile.found && from_profile.source == "profile" &&
              from_profile.version == "4.10.2891.0");

    WidevineCdmInfo from_override =
        DiscoverWidevineCdm(root_cache, {override_dir});
    Check("override takes precedence over profile",
          from_override.found && from_override.source == "override" &&
              from_override.version == "4.10.2830.0");

    // Hint file write / parse / clear.
    Check("WriteWidevineHintFile succeeds",
          WriteWidevineHintFile(root_cache, override_dir));
    std::string hint_text;
    Check("hint file exists and is readable",
          ReadFileUtf8Path(WidevineHintFilePath(root_cache), &hint_text));
    Json hint_json;
    Check("hint file contains valid Path JSON",
          ParseJson(hint_text, &hint_json) && hint_json.is_object() &&
              hint_json.value("Path", "") == override_dir);
    Check("ClearWidevineHintFile removes hint file",
          ClearWidevineHintFile(root_cache) &&
              !FileExists(WidevineHintFilePath(root_cache)));

    std::filesystem::remove_all(tmp);
  }

  std::printf("media-tests: summary checks=%d failed=%d\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
