#include "engine/extensions/bundled.h"

#include <atomic>
#include <optional>

#include "include/cef_parser.h"

#include "core/block_list.h"
#include "core/codec.h"
#include "core/site.h"
#include "engine/extensions/site_blocking.h"
#include "platform/platform.h"

namespace birch::engine::extensions {

namespace {

core::BlockList g_list;  // written once on the UI thread, then read-only
std::atomic<bool> g_ready{false};
std::atomic<int> g_blocked{0};

class BuiltInHandler : public CefResourceRequestHandler {
 public:
  explicit BuiltInHandler(bool is_private) : private_(is_private) {}
  cef_return_value_t OnBeforeResourceLoad(CefRefPtr<CefBrowser> browser,
                                          CefRefPtr<CefFrame>,
                                          CefRefPtr<CefRequest> request,
                                          CefRefPtr<CefCallback>) override {
    if (!g_ready.load() || request->GetResourceType() == RT_MAIN_FRAME) {
      return RV_CONTINUE;
    }
    CefURLParts parts;
    if (!CefParseURL(request->GetURL(), parts)) {
      return RV_CONTINUE;
    }
    std::string scheme = CefString(&parts.scheme).ToString();
    if (scheme != "http" && scheme != "https" && scheme != "ws" &&
        scheme != "wss") {
      return RV_CONTINUE;
    }
    if (core::BlockListHas(g_list, CefString(&parts.host).ToString())) {
      // Blocking switched off for the tab's own site (per-site toggle).
      CefRefPtr<CefFrame> top = browser ? browser->GetMainFrame() : nullptr;
      if (top) {
        std::optional<std::string> host =
            core::UrlHost(top->GetURL().ToString());
        if (host && BlockingOffForHost(private_, *host)) {
          NoteBuiltInExempted();
          return RV_CONTINUE;
        }
      }
      g_blocked++;
      return RV_CANCEL;
    }
    return RV_CONTINUE;
  }

 private:
  bool private_;
  IMPLEMENT_REFCOUNTING(BuiltInHandler);
};

}  // namespace

void PrepareBuiltInBlocking() {
  if (g_ready.load()) {
    return;
  }
  std::string dir = BundledBlockerDir();
  std::string manifest;
  if (dir.empty() ||
      !core::ReadFileUtf8Path(core::JoinPath(dir, "manifest.json"), &manifest)) {
    platform::Log("blocking: built-in list unavailable (no bundled rules)");
    return;
  }
  std::unordered_set<std::string> block, allow;
  for (const std::string& rel : core::DefaultRuleFiles(manifest)) {
    std::string text;
    std::string path = dir + (rel.empty() || rel[0] != '/' ? "/" : "") + rel;
    if (core::ReadFileUtf8Path(path, &text) &&
        core::CollectDnrDomains(text, &block, &allow)) {
      g_list.files_read++;
    }
  }
  for (const std::string& d : allow) {
    block.erase(d);
  }
  g_list.domains = std::move(block);
  g_ready.store(true);
  platform::Log("blocking: built-in list ready files=" +
                std::to_string(g_list.files_read) +
                " domains=" + std::to_string(g_list.domains.size()));
}

CefRefPtr<CefResourceRequestHandler> BuiltInBlockingHandler(bool is_private) {
  static CefRefPtr<CefResourceRequestHandler> normal = new BuiltInHandler(false);
  static CefRefPtr<CefResourceRequestHandler> priv = new BuiltInHandler(true);
  return is_private ? priv : normal;
}

size_t BuiltInListSize() {
  return g_ready.load() ? g_list.domains.size() : 0;
}

int BuiltInBlockedCount() {
  return g_blocked.load();
}

std::string BundledBlockerDir() {
  std::string dir = core::JoinPath(
      core::JoinPath(platform::ExecutableDir(), "extensions"), "ubol");
  return core::FileExists(core::JoinPath(dir, "manifest.json")) ? dir
                                                                : std::string();
}

void AddBundledExtensions(CefRefPtr<CefCommandLine> command_line) {
  std::string dir = BundledBlockerDir();
  if (dir.empty()) {
    platform::Log("blocking: bundled uBlock Origin Lite missing");
    return;
  }
  std::string list = command_line->GetSwitchValue("load-extension").ToString();
  if (!list.empty()) {
    command_line->RemoveSwitch("load-extension");
    list += ",";
  }
  command_line->AppendSwitchWithValue("load-extension", list + dir);
  platform::Log("blocking: bundled uBlock Origin Lite loaded");
}

}  // namespace birch::engine::extensions
