#include "engine/media/media.h"

#include <vector>

#include "core/codec.h"
#include "include/cef_preference.h"
#include "include/cef_values.h"
#include "platform/platform.h"

#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#endif

namespace birch::engine::media {

namespace {

std::string g_root_cache_dir;
core::MediaPrefs g_prefs;
bool g_drm_at_startup = false;
core::WidevineCdmInfo g_widevine;
bool g_system_h264 = false;
std::string g_h264_backend;

void MergeFeatureList(CefRefPtr<CefCommandLine> cl, const char* name,
                      const std::string& features) {
  if (features.empty()) return;
  std::string merged = features;
  std::string existing = cl->GetSwitchValue(name).ToString();
  if (!existing.empty()) {
    merged = existing + "," + features;
    cl->RemoveSwitch(name);
  }
  cl->AppendSwitchWithValue(name, merged);
}

std::vector<std::string> OverrideWidevineDirs() {
  std::vector<std::string> dirs;
  for (const char* env_name :
       {"AUREO_WIDEVINE_CDM_PATH", "BIRCH_WIDEVINE_CDM_PATH"}) {
    std::string val = platform::Env(env_name);
    if (!val.empty()) dirs.push_back(std::move(val));
  }
  return dirs;
}

void ProbeHostH264Backend() {
#if defined(_WIN32)
  g_system_h264 = true;
  g_h264_backend = "Windows Media Foundation";
#elif defined(__linux__)
  // Probe standard multiarch system directories for host-installed FFmpeg
  // libavcodec (ABI 58-62). Aureo never bundles patented H.264 binaries.
  static const char* const kLibDirs[] = {
      "/usr/lib/x86_64-linux-gnu",
      "/usr/lib/aarch64-linux-gnu",
      "/usr/lib64",
      "/usr/lib",
  };
  static const char* const kSons[] = {
      "libavcodec.so.62", "libavcodec.so.61", "libavcodec.so.60",
      "libavcodec.so.59", "libavcodec.so.58",
  };
  g_system_h264 = false;
  g_h264_backend = "Linux system libavcodec (not found)";
  for (const char* dir : kLibDirs) {
    for (const char* so : kSons) {
      const std::string path = core::JoinPath(dir, so);
      if (core::FileExists(path)) {
        g_system_h264 = true;
        g_h264_backend = std::string("Linux system ") + so;
        return;
      }
    }
  }
#else
  g_system_h264 = false;
  g_h264_backend = "Host OS media backend";
#endif
}

CefRefPtr<CefValue> BoolValue(bool b) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetBool(b);
  return v;
}

CefRefPtr<CefValue> IntValue(int i) {
  CefRefPtr<CefValue> v = CefValue::Create();
  v->SetInt(i);
  return v;
}

}  // namespace

void PrepareBeforeCefInit(const std::string& profile_dir,
                          const std::string& root_cache_dir) {
  g_root_cache_dir = root_cache_dir;
  g_prefs = core::LoadMediaPrefs(profile_dir);
  if (platform::IsTestRun() && platform::EnvOn("BIRCH_TEST_DRM")) {
    g_prefs.play_drm_content = true;
  }
  g_drm_at_startup = g_prefs.play_drm_content;

  ProbeHostH264Backend();
  platform::Log("media: H.264 host backend: " + g_h264_backend +
                " (OpenH264 WebRTC enabled)");

  g_widevine =
      core::DiscoverWidevineCdm(root_cache_dir, OverrideWidevineDirs());
  if (g_prefs.play_drm_content) {
    if (g_widevine.found) {
      if (core::WriteWidevineHintFile(root_cache_dir, g_widevine.directory)) {
        platform::Log("media: Widevine CDM ready (" + g_widevine.source +
                      ", version=" +
                      (g_widevine.version.empty() ? "unknown"
                                                  : g_widevine.version) +
                      ")");
      } else {
        platform::Log("media: Widevine CDM found but hint file could not be written");
      }
    } else {
      core::ClearWidevineHintFile(root_cache_dir);
      platform::Log("media: DRM enabled; no local Widevine CDM found (on-demand download enabled)");
    }
  } else {
    core::ClearWidevineHintFile(root_cache_dir);
    platform::Log("media: DRM off (Widevine not preloaded)");
  }
}

void ApplyMediaSwitches(CefRefPtr<CefCommandLine> command_line) {
  if (!command_line) return;
  // Cisco OpenH264 software encoder for WebRTC (BSD-licensed / Cisco royalty-
  // covered at $0 cost) plus host OS hardware/platform media backends.
#if defined(_WIN32)
  std::string features = "OpenH264SoftwareEncoder";
  // Media Foundation gives up on media with sound on a computer that has no
  // sound output (0xC00D36FA). Chromium's own player copes. Read once, at start.
  if (waveOutGetNumDevs() > 0) {
    features += ",MediaFoundationClearPlayback";
  } else {
    platform::Log("media: no sound output; Media Foundation playback left off");
  }
  MergeFeatureList(command_line, "enable-features", features);
#elif defined(__linux__)
  MergeFeatureList(command_line, "enable-features",
                   "OpenH264SoftwareEncoder,AcceleratedVideoDecodeLinuxGL,"
                   "AcceleratedVideoDecodeLinuxZeroCopyGL");
#else
  MergeFeatureList(command_line, "enable-features", "OpenH264SoftwareEncoder");
#endif
}

void ApplyMediaProfilePrefs(CefRefPtr<CefRequestContext> context,
                            const char* label) {
  if (!context) return;
  // 1 = ALLOW, 2 = BLOCK.
  const int setting = g_prefs.play_drm_content ? 1 : 2;
  CefString error;
  bool ok = context->SetPreference(
      "profile.default_content_setting_values.protected_media_identifier",
      IntValue(setting), error);
  platform::Log(std::string("media: pref ") + label +
                " protected_media_identifier=" +
                (g_prefs.play_drm_content ? "allow" : "block") + " -> " +
                (ok ? "set" : "not set (" + error.ToString() + ")"));
}

void ApplyMediaLocalStatePrefs() {
  CefRefPtr<CefPreferenceManager> local =
      CefPreferenceManager::GetGlobalPreferenceManager();
  if (!local) return;
  // Component updates stay off by default; when the user enables DRM playback,
  // Chromium's WidevineCdmComponentInstaller can fetch Widevine on demand.
  CefString error;
  bool ok = local->SetPreference("component_updates.component_updates_enabled",
                                 BoolValue(g_prefs.play_drm_content), error);
  platform::Log(std::string("media: local-state component_updates_enabled=") +
                (g_prefs.play_drm_content ? "true" : "false") + " -> " +
                (ok ? "set" : "not set (" + error.ToString() + ")"));
}

bool DrmEnabled() { return g_prefs.play_drm_content; }

bool DrmEnabledAtStartup() { return g_drm_at_startup; }

MediaStatus CurrentStatus() {
  MediaStatus s;
  s.drm_enabled = g_prefs.play_drm_content;
  s.drm_enabled_at_startup = g_drm_at_startup;
#if defined(__linux__)
  // On Linux the Chromium zygote preloads Widevine before forking, so toggling
  // DRM on or off takes full effect after restarting Aureo.
  s.drm_restart_required = (g_prefs.play_drm_content != g_drm_at_startup);
#else
  s.drm_restart_required = false;
#endif
  s.widevine = g_widevine;
  s.system_h264_available = g_system_h264;
  s.h264_backend = g_h264_backend;
  s.openh264_webrtc_enabled = true;
  return s;
}

std::string SetDrmEnabled(const std::string& profile_dir, bool enabled) {
  g_prefs.play_drm_content = enabled;
  if (!core::SaveMediaPrefs(profile_dir, g_prefs)) {
    return "Media settings could not be saved.";
  }
  if (!g_root_cache_dir.empty()) {
    g_widevine =
        core::DiscoverWidevineCdm(g_root_cache_dir, OverrideWidevineDirs());
    if (enabled && g_widevine.found) {
      core::WriteWidevineHintFile(g_root_cache_dir, g_widevine.directory);
    } else if (!enabled) {
      core::ClearWidevineHintFile(g_root_cache_dir);
    }
  }
  ApplyMediaProfilePrefs(CefRequestContext::GetGlobalContext(), "profile");
  ApplyMediaLocalStatePrefs();
  platform::Log(std::string("media: playDrmContent -> ") +
                (enabled ? "on" : "off"));
  return std::string();
}

}  // namespace birch::engine::media
