// Zero-cost H.264 (host OS media backend + Cisco OpenH264) and Widevine DRM
// integration for Aureo's Chromium/CEF edition.
#ifndef BIRCH_ENGINE_MEDIA_MEDIA_H_
#define BIRCH_ENGINE_MEDIA_MEDIA_H_

#include <string>

#include "core/media_prefs.h"
#include "core/widevine.h"
#include "include/cef_command_line.h"
#include "include/cef_request_context.h"

namespace birch::engine::media {

struct MediaStatus {
  bool drm_enabled = false;
  bool drm_enabled_at_startup = false;
  bool drm_restart_required = false;
  core::WidevineCdmInfo widevine;
  bool system_h264_available = false;
  std::string h264_backend;  // e.g. "Linux system libavcodec", "Windows Media Foundation"
  bool openh264_webrtc_enabled = true;
};

// Called before CefInitialize (from FillSettings) so the Linux zygote sees the
// Widevine hint file when DRM is enabled, or has no hint file when DRM is off.
void PrepareBeforeCefInit(const std::string& profile_dir,
                          const std::string& root_cache_dir);

// Applies host OS media backend switches (Windows Media Foundation, Linux
// VA-API / accelerated decode, OpenH264 WebRTC) without bundling patented code.
void ApplyMediaSwitches(CefRefPtr<CefCommandLine> command_line);

// Applies DRM content setting (protected_media_identifier) on a request context.
void ApplyMediaProfilePrefs(CefRefPtr<CefRequestContext> context,
                            const char* label);

// Applies component_updates_enabled in Local State (enabled only when DRM is on
// so Widevine CDM can be downloaded on demand).
void ApplyMediaLocalStatePrefs();

// Live query used by privacy::ApplySwitches, Page::Client::OnShowPermissionPrompt,
// and Settings.
bool DrmEnabled();
bool DrmEnabledAtStartup();
MediaStatus CurrentStatus();

// Updates "Play DRM-controlled content", persists media.json, updates the
// Linux Widevine hint file and live Chromium preferences.
std::string SetDrmEnabled(const std::string& profile_dir, bool enabled);

}  // namespace birch::engine::media

#endif  // BIRCH_ENGINE_MEDIA_MEDIA_H_
