#include "core/retired_logins.h"

#include <filesystem>
#include <system_error>

#include "core/codec.h"

namespace birch::core {
namespace {

std::string ListPath(const std::string& profile_dir) {
  return JoinPath(profile_dir, "retired-logins.txt");
}

// Only well-formed UUIDs come back, so a damaged file can never name a path.
std::set<std::string> ReadList(const std::string& profile_dir) {
  std::set<std::string> ids;
  std::string text;
  if (!ReadFileUtf8Path(ListPath(profile_dir), &text)) return ids;
  for (const std::string& line : Split(text, '\n')) {
    std::string id;
    if (ParseUuid(line, &id)) ids.insert(id);
  }
  return ids;
}

bool WriteList(const std::string& profile_dir, const std::set<std::string>& ids) {
  if (ids.empty()) return RemoveFileUtf8Path(ListPath(profile_dir));
  std::string text;
  for (const std::string& id : ids) text += id + "\n";
  return WriteFileAtomic(ListPath(profile_dir), text);
}

}  // namespace

bool RetireLogins(const std::string& profile_dir, const std::string& profile_id) {
  std::string id;
  if (!ParseUuid(profile_id, &id)) return false;
  std::set<std::string> ids = ReadList(profile_dir);
  ids.insert(id);
  return WriteList(profile_dir, ids);
}

size_t DeleteRetiredLogins(const std::string& profile_dir,
                           const std::set<std::string>& in_use) {
  const std::set<std::string> ids = ReadList(profile_dir);
  if (ids.empty()) return 0;
  std::set<std::string> used;
  for (const std::string& raw : in_use) {
    std::string id;
    if (ParseUuid(raw, &id)) used.insert(id);
  }
  std::set<std::string> left;
  size_t deleted = 0;
  for (const std::string& id : ids) {
    if (used.count(id)) continue;
    const std::string folder =
        JoinPath(JoinPath(profile_dir, "Chromium"), "Space-" + id);
    std::error_code error;
    const auto removed = std::filesystem::remove_all(
        std::filesystem::path(reinterpret_cast<const char8_t*>(folder.c_str())), error);
    if (error) {
      left.insert(id);
    } else if (removed > 0) {
      ++deleted;
    }
  }
  WriteList(profile_dir, left);
  return deleted;
}

}  // namespace birch::core
