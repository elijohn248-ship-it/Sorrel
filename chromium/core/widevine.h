// Zero-cost Widevine CDM discovery and Linux zygote hint-file management.
// Engine-free so it can be unit-tested without CEF.
//
// Chromium/CEF is built with enable_widevine=true, which supports:
//  - On Linux: preloading a Widevine CDM directory referenced by
//    <root_cache_path>/WidevineCdm/latest-component-updated-widevine-cdm
//    (a JSON object {"Path": "<cdm_dir>"}) before the zygote forks.
//  - On Windows & Linux: on-demand download via Chromium's built-in
//    WidevineCdmComponentInstaller when component updates are enabled.
#ifndef BIRCH_CORE_WIDEVINE_H_
#define BIRCH_CORE_WIDEVINE_H_

#include <string>
#include <vector>

namespace birch::core {

struct WidevineCdmInfo {
  bool found = false;
  std::string directory;     // directory containing manifest.json
  std::string library_path;  // full path to libwidevinecdm.so / widevinecdm.dll
  std::string version;       // "version" from manifest.json (if present)
  std::string source;        // "override", "profile", "system", etc.
};

// Validates that |dir| contains a readable manifest.json and the platform's
// Widevine CDM binary under _platform_specific/<arch>/.
bool ValidateWidevineDir(const std::string& dir, WidevineCdmInfo* out);

// Searches |extra_dirs|, the profile's own WidevineCdm component folder under
// |root_cache_dir|, and standard OS/browser install locations (on Linux:
// /opt/google/chrome/WidevineCdm, /usr/lib/chromium/WidevineCdm, etc.).
WidevineCdmInfo DiscoverWidevineCdm(
    const std::string& root_cache_dir,
    const std::vector<std::string>& extra_dirs = {});

// Returns <root_cache_dir>/WidevineCdm/latest-component-updated-widevine-cdm.
std::string WidevineHintFilePath(const std::string& root_cache_dir);

// Writes Chromium's Linux zygote hint file pointing to |cdm_dir|.
bool WriteWidevineHintFile(const std::string& root_cache_dir,
                           const std::string& cdm_dir);

// Removes the Linux zygote hint file so Widevine is not preloaded when DRM is
// turned off.
bool ClearWidevineHintFile(const std::string& root_cache_dir);

// Compares dotted numeric version strings (e.g., "4.10.2830.0" > "4.10.2710.0").
int CompareNumericVersions(const std::string& a, const std::string& b);

}  // namespace birch::core

#endif  // BIRCH_CORE_WIDEVINE_H_
