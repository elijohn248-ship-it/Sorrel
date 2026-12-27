# Zero-Cost Widevine DRM & H.264 Playback in Aureo

Aureo uses strictly **$0** approaches for H.264 playback and Widevine DRM—no paid SDKs, no paid codec licenses, and no paid third-party services.

## Engine Architecture

Aureo is a dual-engine browser:

| Platform | Engine | H.264 Strategy ($0) | DRM Strategy ($0) |
|---|---|---|---|
| **macOS** (`Sources/`) | Native Apple **WebKit (`WKWebView`)** | OS-provided **VideoToolbox** (native, zero bundled codecs) | OS-provided **FairPlay / WebKit EME** (native; Widevine not used on WebKit) |
| **Linux** (`chromium/`) | **Chromium Embedded Framework (CEF 158)** | Host OS **VA-API** (`AcceleratedVideoDecodeLinuxGL`) + system FFmpeg **`libavcodec` 58–62** dynamic loader (`chromium/cef-patches/system-codecs-wip/`) + **Cisco OpenH264** for WebRTC/fallback | **Widevine EME** (`enable_widevine=true` in stock CEF) + opt-in Settings toggle + automatic **Linux system Widevine CDM discovery** + on-demand Component Updater |
| **Windows** (`chromium/`) | **Chromium Embedded Framework (CEF 158)** | Host OS **Windows Media Foundation** (`MediaFoundationClearPlayback`) + **Cisco OpenH264** for WebRTC/fallback | **Widevine EME** (`enable_widevine=true` in stock CEF) + opt-in Settings toggle + on-demand Component Updater |

## 1. Zero-Cost H.264 Playback

- **No patented H.264 source or binaries are bundled** in the repository.
- **Host OS Media Backends** (`chromium/engine/media/media.cc`):
  - **Windows**: Enables `MediaFoundationClearPlayback` (only when the computer has a sound output at start; without one Media Foundation fails on media with sound) and `OpenH264SoftwareEncoder`.
  - **Linux**: Enables `AcceleratedVideoDecodeLinuxGL`, `AcceleratedVideoDecodeLinuxZeroCopyGL`, and `OpenH264SoftwareEncoder`, and probes standard system library paths for host-installed `libavcodec.so.{58..62}`. Software H.264/AAC decoding via host `libavcodec` is staged in `chromium/cef-patches/system-codecs-wip/` for custom CEF builds.
  - **macOS**: `WKWebView` delegates media decoding directly to macOS VideoToolbox.
- **Cisco OpenH264 (WebRTC / Fallback)**:
  - Chromium's `OpenH264SoftwareEncoder` is enabled for WebRTC.
  - For standalone/fallback Cisco OpenH264 binaries (covered under Cisco's MPEG-LA patent royalty agreement at $0 cost when downloaded directly from Cisco), run:
    ```bash
    python3 -I chromium/tools/fetch_openh264.py --dest <profile>/OpenH264
    ```

## 2. Zero-Cost Widevine / DRM Integration (Chromium/CEF)

- **Privacy-Safe Default**: DRM is **OFF** by default (`playDrmContent: false` in `<profile>/media.json`). When off:
  - `--disable-component-update` and `component_updates.component_updates_enabled = false` remain active (zero unsolicited background requests).
  - `protected_media_identifier` is blocked (`2`), and `OnShowPermissionPrompt` denies `CEF_PERMISSION_TYPE_PROTECTED_MEDIA_IDENTIFIER`.
  - Any Linux Widevine hint file is removed so the zygote never preloads Widevine.
- **Settings Toggle**: **Settings ▸ Websites ▸ Media & DRM ▸ Play DRM-controlled content** (`settings.drm` UI-channel message).
- **Linux System Widevine CDM Discovery** (`chromium/core/widevine.cc`):
  - When enabled, Aureo discovers an existing Widevine CDM (`manifest.json` + `_platform_specific/linux_x64/libwidevinecdm.so`) in:
    1. `AUREO_WIDEVINE_CDM_PATH` or `BIRCH_WIDEVINE_CDM_PATH` (explicit override)
    2. `<profile>/Chromium/WidevineCdm/<version>` (on-demand downloaded CDM)
    3. Standard system/browser paths (`/opt/google/chrome/WidevineCdm`, `/usr/lib/chromium/WidevineCdm`, `/usr/lib/chromium-browser/WidevineCdm`, `/opt/brave.com/brave/WidevineCdm`, `/opt/vivaldi/WidevineCdm`, `/usr/share/widevine/WidevineCdm`, `~/.local/lib/WidevineCdm`, `~/.config/*/WidevineCdm`).
  - Before `CefInitialize()`, Aureo writes Chromium's Linux zygote hint file `<profile>/Chromium/WidevineCdm/latest-component-updated-widevine-cdm` (`{"Path": "<cdm_dir>"}`). Because the Linux zygote preloads Widevine before forking, toggling DRM on Linux prompts a restart.
- **On-Demand Download**: When DRM is enabled, `--disable-component-update` is omitted and `component_updates.component_updates_enabled` is set to `true` so Chromium's built-in `WidevineCdmComponentInstaller` can download Widevine on demand if no local CDM is present.

## 3. Zero-Cost Signing & Packaging Readiness

- **Widevine VMP `.sig` Hook** (`chromium/tools/sign_vmp.py`):
  - Wired into `.github/workflows/chromium-shell.yml` for Windows and Linux.
  - Reads `WIDEVINE_VMP_SIGN_CMD` or `WIDEVINE_VMP_PRIVATE_KEY` + `WIDEVINE_VMP_CERT`.
  - Gracefully exits `0` when no credentials are set so local builds and forks stay 100% free and functional.
- **Windows OSS Code Signing (SignPath.io)**:
  - Optional step in `.github/workflows/chromium-shell.yml` gated on `SIGNPATH_API_TOKEN` + `SIGNPATH_ORGANIZATION_ID`. Gracefully skips when unset.

## 4. Platform Limitations & External Registrations

| Capability | Works Out of the Box ($0) | Requires Free External Registration ($0) | Requires Paid OS Vendor Account |
|---|---|---|---|
| **macOS H.264 & FairPlay (WebKit)** | Yes (via OS `WKWebView` / VideoToolbox) | No | macOS app notarization / Developer ID ($99/yr Apple Developer Program) — not required for local builds or Gatekeeper "Open Anyway" |
| **Linux H.264 (VA-API / system `libavcodec` + OpenH264)** | Yes (host OS FFmpeg `libavcodec` + OpenH264 WebRTC; full browser software H.264/AAC requires building CEF with `system-codecs-wip`) | No | No |
| **Linux Widevine L3 DRM** | Yes (when Widevine CDM is discovered on the system or downloaded on demand; L3 on Linux does not require VMP binary signing) | Optional: Google Widevine OSS agreement for official CDM redistribution | No |
| **Windows H.264 (Media Foundation + OpenH264)** | Yes (OS Media Foundation + OpenH264 WebRTC) | No | No |
| **Windows Widevine L3 DRM (VMP)** | EME + on-demand CDM download wired; test/unprotected VMP streams work | **Yes**: Google Widevine OSS license/VMP signing certificate ($0 for qualifying OSS projects) + **SignPath.io** OSS code signing ($0 for qualifying OSS projects) for commercial VMP-enforcing services (Netflix, Disney+, etc.) | No (SignPath.io covers OSS Authenticode signing at $0) |
| **macOS Chromium/Widevine VMP** | N/A (Aureo on macOS uses WebKit, not Chromium) | Google Widevine VMP cert ($0) | Apple Developer ID ($99/yr) if shipping a Chromium-based macOS build with VMP |
