#include "app/import_files.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

#if defined(__linux__)
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "core/codec.h"
#include "core/import.h"
#include "platform/platform.h"

namespace birch::app::import_files {

namespace fs = std::filesystem;

namespace {

fs::path PathOf(const std::string& s) {
#if defined(__cpp_char8_t)
  return fs::path(std::u8string(s.begin(), s.end()));
#else
  return fs::u8path(s);
#endif
}

// Where a source keeps its profiles. Test runs may replace the whole table
// with BIRCH_IMPORT_ROOT/<source id>.
std::vector<std::string> BaseDirs(const std::string& id) {
  std::vector<std::string> out;
  if (platform::IsTestRun()) {
    const std::string root = platform::Env("BIRCH_IMPORT_ROOT");
    if (!root.empty()) {
      out.push_back(core::JoinPath(root, id));
      return out;
    }
  }
#if defined(_WIN32)
  const std::string local = platform::Env("LOCALAPPDATA");
  if (local.empty()) return out;
  static const std::pair<const char*, const char*> table[] = {
      {"chrome", "Google\\Chrome\\User Data"},
      {"chromium", "Chromium\\User Data"},
      {"brave", "BraveSoftware\\Brave-Browser\\User Data"},
      {"edge", "Microsoft\\Edge\\User Data"},
      {"vivaldi", "Vivaldi\\User Data"},
      {"helium", "imput\\Helium\\User Data"},
  };
  for (const auto& [key, rel] : table) {
    if (id == key) out.push_back(core::JoinPath(local, rel));
  }
#else
  std::string config = platform::Env("XDG_CONFIG_HOME");
  const std::string home = platform::Env("HOME");
  if (config.empty() || config[0] != '/') {
    if (home.empty() || home[0] != '/') return out;
    config = core::JoinPath(home, ".config");
  }
  static const std::pair<const char*, const char*> table[] = {
      {"chrome", "google-chrome"},
      {"chromium", "chromium"},
      {"brave", "BraveSoftware/Brave-Browser"},
      {"edge", "microsoft-edge"},
      {"vivaldi", "vivaldi"},
      {"helium", "net.imput.helium"},
  };
  for (const auto& [key, rel] : table) {
    if (id == key) out.push_back(core::JoinPath(config, rel));
  }
  if (id == "chromium" && !home.empty() && home[0] == '/') {
    out.push_back(core::JoinPath(home, "snap/chromium/common/chromium"));
  }
#endif
  return out;
}

bool IsProfileName(const std::string& name) {
  if (name == "Default") return true;
  if (name.rfind("Profile ", 0) != 0 || name.size() == 8 || name.size() > 16) return false;
  return std::all_of(name.begin() + 8, name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

}  // namespace

std::vector<Profile> FindProfiles(const std::string& source_id) {
  std::vector<Profile> out;
  const core::importer::Source* source = core::importer::FindSource(source_id);
  if (!source || source->kind != core::importer::SourceKind::kChromium) return out;
  for (const std::string& base : BaseDirs(source_id)) {
    std::vector<std::string> names = core::ListDirectory(base);
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
      if (a == "Default" || b == "Default") return a == "Default" && b != "Default";
      if (a.size() != b.size()) return a.size() < b.size();  // Profile 2 before Profile 10
      return a < b;
    });
    for (const std::string& name : names) {
      if (!IsProfileName(name) || out.size() >= 32) continue;
      const std::string file = core::JoinPath(core::JoinPath(base, name), "Bookmarks");
      std::error_code ec;
      if (fs::is_regular_file(PathOf(file), ec)) out.push_back({name, file});
    }
    if (!out.empty()) break;  // the first folder that has profiles
  }
  return out;
}

ReadResult ReadCapped(const std::string& path, size_t max_bytes, bool own_files_only,
                      std::string* data) {
  data->clear();
  const fs::path p = PathOf(path);
  std::error_code ec;
  if (!fs::exists(p, ec)) return ReadResult::kMissing;
  if (!fs::is_regular_file(p, ec)) return ReadResult::kNotAFile;
#if defined(__linux__)
  if (own_files_only) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0 || st.st_uid != ::geteuid()) return ReadResult::kNotYours;
  }
#else
  (void)own_files_only;
#endif
  const auto size = fs::file_size(p, ec);
  if (ec) return ReadResult::kError;
  if (size > max_bytes) return ReadResult::kTooLarge;
  std::ifstream in(p, std::ios::binary);
  if (!in) return ReadResult::kError;
  data->resize(static_cast<size_t>(size));
  in.read(data->data(), static_cast<std::streamsize>(size));
  if (in.bad()) {
    data->clear();
    return ReadResult::kError;
  }
  data->resize(static_cast<size_t>(in.gcount()));
  return ReadResult::kOk;
}

std::string Describe(ReadResult result) {
  switch (result) {
    case ReadResult::kOk: return std::string();
    case ReadResult::kMissing: return "That file could not be found.";
    case ReadResult::kTooLarge: return "That file is too large (over 50 MB).";
    case ReadResult::kNotAFile: return "That is not a regular file.";
    case ReadResult::kNotYours: return "That file belongs to another user.";
    case ReadResult::kError: return "That file could not be read.";
  }
  return "That file could not be read.";
}

}  // namespace birch::app::import_files
