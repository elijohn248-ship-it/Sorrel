#include "engine/spelling.h"

#include "core/codec.h"
#include "platform/platform.h"

namespace birch::engine {

namespace {
// The name Chromium 158 looks for (language, then its dictionary version).
const char kDictionary[] = "en-US-10-2.bdic";
bool g_ready = false;
}  // namespace

void InstallSpellingDictionary(const std::string& root) {
  g_ready = false;
  std::string ours, there;
  if (!core::ReadFileUtf8Path(
          core::JoinPath(core::JoinPath(platform::ExecutableDir(), "spelling"), kDictionary), &ours) ||
      ours.empty()) {
    platform::Log("spelling: off (no bundled dictionary)");
    return;
  }
  const std::string folder = core::JoinPath(root, "Dictionaries");
  const std::string path = core::JoinPath(folder, kDictionary);
  if (!core::ReadFileUtf8Path(path, &there) || there != ours) {
    if (!core::MakeDirectories(folder) || !core::WriteFileAtomic(path, ours)) {
      platform::Log("spelling: off (the dictionary could not be copied)");
      return;
    }
  }
  g_ready = true;
  platform::Log("spelling: bundled en-US dictionary in place");
}

bool SpellingReady() { return g_ready; }

}  // namespace birch::engine
