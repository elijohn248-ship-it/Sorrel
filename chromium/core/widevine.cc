#include "core/widevine.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <vector>

#include "core/codec.h"
#include "core/json.h"

namespace birch::core {

namespace {

std::vector<std::string> PlatformSubpaths() {
#if defined(_WIN32)
#if defined(_M_ARM64) || defined(__aarch64__)
  return {"_platform_specific/win_arm64/widevinecdm.dll"};
#else
  return {"_platform_specific/win_x64/widevinecdm.dll",
          "_platform_specific/win_x86/widevinecdm.dll"};
#endif
#elif defined(__linux__)
#if defined(__aarch64__)
  return {"_platform_specific/linux_arm64/libwidevinecdm.so"};
#else
  return {"_platform_specific/linux_x64/libwidevinecdm.so"};
#endif
#else
  return {};
#endif
}

std::vector<int> ParseVersionParts(const std::string& v) {
  std::vector<int> parts;
  size_t i = 0;
  while (i < v.size()) {
    size_t dot = v.find('.', i);
    std::string seg =
        (dot == std::string::npos) ? v.substr(i) : v.substr(i, dot - i);
    if (seg.empty()) return {};
    int val = 0;
    for (char c : seg) {
      if (c < '0' || c > '9') return {};
      val = val * 10 + (c - '0');
    }
    parts.push_back(val);
    if (dot == std::string::npos) break;
    i = dot + 1;
  }
  return parts;
}

// Checks a versioned parent directory like <dir>/WidevineCdm containing
// version subdirectories ("4.10.2830.0", ...), picking the highest valid one.
bool FindBestInVersionedParent(const std::string& parent,
                               const std::string& source,
                               WidevineCdmInfo* out) {
  std::vector<std::string> entries = ListDirectory(parent);
  if (entries.empty()) return false;
  std::sort(entries.begin(), entries.end(),
            [](const std::string& a, const std::string& b) {
              return CompareNumericVersions(a, b) > 0;
            });
  for (const std::string& entry : entries) {
    if (entry.empty() || entry[0] == '.') continue;
    WidevineCdmInfo candidate;
    if (ValidateWidevineDir(JoinPath(parent, entry), &candidate)) {
      candidate.source = source;
      *out = std::move(candidate);
      return true;
    }
  }
  return false;
}

bool TryCandidate(const std::string& dir, const std::string& source,
                  WidevineCdmInfo* out) {
  if (dir.empty()) return false;
  WidevineCdmInfo candidate;
  if (ValidateWidevineDir(dir, &candidate)) {
    candidate.source = source;
    *out = std::move(candidate);
    return true;
  }
  return FindBestInVersionedParent(dir, source, out);
}

std::string EnvString(const char* name) {
#if defined(_WIN32)
  // Wide, then UTF-8 like every path here: a user name may not fit the ANSI
  // code page (and MSVC refuses plain getenv).
  wchar_t* wide = nullptr;
  size_t size = 0;
  const std::wstring key(name, name + std::char_traits<char>::length(name));
  if (_wdupenv_s(&wide, &size, key.c_str()) != 0 || !wide) return std::string();
  const std::u8string val = std::filesystem::path(wide).u8string();
  std::free(wide);
  return std::string(val.begin(), val.end());
#else
  const char* val = std::getenv(name);
  return val ? std::string(val) : std::string();
#endif
}

}  // namespace

int CompareNumericVersions(const std::string& a, const std::string& b) {
  std::vector<int> pa = ParseVersionParts(a);
  std::vector<int> pb = ParseVersionParts(b);
  if (pa.empty() && pb.empty()) {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
  }
  if (pa.empty()) return -1;
  if (pb.empty()) return 1;
  const size_t n = std::max(pa.size(), pb.size());
  for (size_t i = 0; i < n; ++i) {
    int va = i < pa.size() ? pa[i] : 0;
    int vb = i < pb.size() ? pb[i] : 0;
    if (va < vb) return -1;
    if (va > vb) return 1;
  }
  return 0;
}

bool ValidateWidevineDir(const std::string& dir, WidevineCdmInfo* out) {
  if (dir.empty()) return false;
  std::string manifest_text;
  if (!ReadFileUtf8Path(JoinPath(dir, "manifest.json"), &manifest_text)) {
    return false;
  }
  Json manifest;
  if (!ParseJson(manifest_text, &manifest) || !manifest.is_object()) {
    return false;
  }
  std::string lib_path;
  for (const std::string& sub : PlatformSubpaths()) {
    std::string candidate = JoinPath(dir, sub);
    if (FileExists(candidate)) {
      lib_path = std::move(candidate);
      break;
    }
  }
  if (lib_path.empty()) return false;

  if (out) {
    out->found = true;
    out->directory = dir;
    out->library_path = lib_path;
    out->version.clear();
    if (auto it = manifest.find("version");
        it != manifest.end() && it->is_string()) {
      out->version = it->get<std::string>();
    }
  }
  return true;
}

WidevineCdmInfo DiscoverWidevineCdm(const std::string& root_cache_dir,
                                    const std::vector<std::string>& extra_dirs) {
  WidevineCdmInfo info;

  // 1. Caller-supplied or environment override paths.
  for (const std::string& dir : extra_dirs) {
    if (TryCandidate(dir, "override", &info)) return info;
  }

  // 2. Aureo's own profile-local WidevineCdm component directory.
  if (!root_cache_dir.empty()) {
    if (TryCandidate(JoinPath(root_cache_dir, "WidevineCdm"), "profile", &info)) {
      return info;
    }
  }

  // 3. Standard host OS / system-installed Widevine CDM locations.
#if defined(__linux__)
  const std::vector<std::string> system_dirs = {
      "/opt/google/chrome/WidevineCdm",
      "/opt/google/chrome-beta/WidevineCdm",
      "/opt/google/chrome-unstable/WidevineCdm",
      "/usr/lib/chromium/WidevineCdm",
      "/usr/lib/chromium-browser/WidevineCdm",
      "/usr/lib64/chromium-browser/WidevineCdm",
      "/opt/brave.com/brave/WidevineCdm",
      "/opt/vivaldi/WidevineCdm",
      "/usr/share/widevine/WidevineCdm",
  };
  for (const std::string& dir : system_dirs) {
    if (TryCandidate(dir, "system", &info)) return info;
  }
  const std::string home = EnvString("HOME");
  if (!home.empty()) {
    const std::vector<std::string> user_dirs = {
        JoinPath(home, ".local/lib/WidevineCdm"),
        JoinPath(home, ".config/google-chrome/WidevineCdm"),
        JoinPath(home, ".config/chromium/WidevineCdm"),
        JoinPath(home, ".config/BraveSoftware/Brave-Browser/WidevineCdm"),
        JoinPath(home, ".config/vivaldi/WidevineCdm"),
    };
    for (const std::string& dir : user_dirs) {
      if (TryCandidate(dir, "system", &info)) return info;
    }
  }
#elif defined(_WIN32)
  const std::string local_app_data = EnvString("LOCALAPPDATA");
  if (!local_app_data.empty()) {
    const std::vector<std::string> win_dirs = {
        JoinPath(local_app_data, "Google/Chrome/User Data/WidevineCdm"),
        JoinPath(local_app_data, "Microsoft/Edge/User Data/WidevineCdm"),
        JoinPath(local_app_data,
                 "BraveSoftware/Brave-Browser/User Data/WidevineCdm"),
    };
    for (const std::string& dir : win_dirs) {
      if (TryCandidate(dir, "system", &info)) return info;
    }
  }
#endif

  return info;
}

std::string WidevineHintFilePath(const std::string& root_cache_dir) {
  return JoinPath(JoinPath(root_cache_dir, "WidevineCdm"),
                  "latest-component-updated-widevine-cdm");
}

bool WriteWidevineHintFile(const std::string& root_cache_dir,
                           const std::string& cdm_dir) {
  if (root_cache_dir.empty() || cdm_dir.empty()) return false;
  const std::string folder = JoinPath(root_cache_dir, "WidevineCdm");
  if (!MakeDirectories(folder)) return false;
  Json hint = Json::object();
  hint["Path"] = cdm_dir;
  return WriteFileAtomic(WidevineHintFilePath(root_cache_dir), DumpJson(hint));
}

bool ClearWidevineHintFile(const std::string& root_cache_dir) {
  if (root_cache_dir.empty()) return true;
  return RemoveFileUtf8Path(WidevineHintFilePath(root_cache_dir));
}

}  // namespace birch::core
