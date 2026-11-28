#include "engine/extensions/site_blocking.h"

#include <atomic>
#include <mutex>

#include "core/site.h"

namespace birch::engine::extensions {

namespace {
std::mutex g_mutex;
std::vector<std::string> g_normal, g_private;
std::atomic<int> g_exempted{0};
}  // namespace

void SetBlockingOffSites(bool is_private, const std::vector<std::string>& sites) {
  std::lock_guard<std::mutex> lock(g_mutex);
  (is_private ? g_private : g_normal) = sites;
}

bool BlockingOffForHost(bool is_private, const std::string& page_host) {
  if (page_host.empty()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  const std::vector<std::string>& list = is_private ? g_private : g_normal;
  return !list.empty() && core::SiteHostIsIn(page_host, list);
}

int BuiltInExemptedCount() { return g_exempted.load(); }
void NoteBuiltInExempted() { g_exempted++; }

}  // namespace birch::engine::extensions
