#include "engine/extensions/bundled.h"

#include <atomic>
#include <filesystem>
#include <optional>
#include <system_error>

#include "include/cef_parser.h"

#include "core/block_list.h"
#include "core/codec.h"
#include "core/site.h"
#include "engine/extensions/site_blocking.h"
#include "platform/platform.h"

namespace birch::engine::extensions {

void SyncUbolCookieNotices(bool enabled, bool startup);
bool IsUbolCookieSyncBusy();
void ShutdownUbolCookieSync();

namespace {

core::BlockList g_list;  // written once on the UI thread, then read-only
core::BlockList g_cookie_list;  // annoyances-cookies domains, read-only once ready
std::atomic<bool> g_ready{false};
std::atomic<bool> g_cookie_ready{false};
std::atomic<bool> g_block_cookie_notices{false};
std::atomic<int> g_blocked{0};

namespace fs = std::filesystem;

fs::path FsPath(const std::string& utf8) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

// |dir| as ubol_page.cc hashes it into the extension id (canonical). Chromium
// hashes the path it is given, so it must be given this form: on Windows a
// short 8.3 name (TEMP under C:\Users\RUNNER~1) would otherwise give the two
// different ids. |dir| unchanged when it can't be resolved.
std::string CanonicalUtf8(const std::string& dir) {
  std::error_code ec;
  const fs::path real = fs::canonical(FsPath(dir), ec);
  if (ec) return dir;
  const std::u8string text = real.u8string();
  return std::string(text.begin(), text.end());
}

// <executable dir>/extensions/ubol, or "" when it isn't there.
std::string InstalledBlockerDir() {
  std::string dir = core::JoinPath(
      core::JoinPath(platform::ExecutableDir(), "extensions"), "ubol");
  return core::FileExists(core::JoinPath(dir, "manifest.json")) ? dir
                                                                : std::string();
}

// What identifies a shipped uBOL: the pin fetch_deps.py writes, else its manifest.
std::string BlockerPin(const std::string& dir) {
  std::string pin;
  if (!core::ReadFileUtf8Path(core::JoinPath(dir, "birch-pin.txt"), &pin) || pin.empty()) {
    pin.clear();
    core::ReadFileUtf8Path(core::JoinPath(dir, "manifest.json"), &pin);
  }
  return pin;
}

// Copies the folders and files under |from| into the existing folder |to|,
// leaving out _metadata/ (another build's index). Folders are made fresh and
// every file is made owner-writable: the installed modes may be read-only, and
// the copy must take Chromium's index and, later, be replaced. Any error, or
// anything but a folder or a regular file, fails the whole copy.
bool CopyTree(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  fs::recursive_directory_iterator it(from, ec);
  if (ec) return false;
  for (const fs::recursive_directory_iterator end{}; it != end;) {
    const fs::path rel = it->path().lexically_relative(from);
    const fs::path target = to / rel;
    const fs::file_status status = it->symlink_status(ec);
    if (ec || rel.empty()) return false;
    if (fs::is_directory(status)) {
      if (it.depth() == 0 && rel == "_metadata") {
        it.disable_recursion_pending();
      } else if (!fs::create_directory(target, ec) || ec) {
        return false;
      }
    } else if (fs::is_regular_file(status)) {
      if (!fs::copy_file(it->path(), target, ec) || ec) return false;
      fs::permissions(target, fs::perms::owner_read | fs::perms::owner_write,
                      fs::perm_options::add, ec);
      if (ec) return false;
    } else {
      return false;
    }
    it.increment(ec);
    if (ec) return false;
  }
  return true;
}

// Puts |staging| where |dest| was.
bool Replace(const fs::path& staging, const fs::path& dest) {
  std::error_code ec;
  fs::remove_all(dest, ec);
  if (ec) return false;
  fs::rename(staging, dest, ec);
  return !ec;
}

// Chromium writes the indexed rulesets of an unpacked extension into the
// extension's own folder (_metadata/), and the installed copy belongs to root
// (/opt on Linux): loading it in place fails with "Internal error while parsing
// rules". So the extension runs from <profile>/extensions/ubol, copied again only
// when the shipped pin changes. The path never changes, so neither do the
// extension's id and its settings. Returns "" when the copy can't be made.
std::string StageBlocker(const std::string& installed) {
  const std::string want = BlockerPin(installed);
  const std::string root = core::JoinPath(platform::ProfileDir(), "extensions");
  const std::string dest = core::JoinPath(root, "ubol");
  if (want.empty()) return std::string();
  if (core::FileExists(core::JoinPath(dest, "manifest.json")) && BlockerPin(dest) == want) {
    return dest;
  }
  const std::string staging = core::JoinPath(root, "ubol.staging");
  std::error_code ignored;
  fs::remove_all(FsPath(staging), ignored);
  const bool ok = core::MakeDirectories(staging) && CopyTree(FsPath(installed), FsPath(staging)) &&
                  BlockerPin(staging) == want && Replace(FsPath(staging), FsPath(dest));
  if (!ok) {
    fs::remove_all(FsPath(staging), ignored);
    return std::string();
  }
  platform::Log("blocking: copied uBlock Origin Lite into the profile");
  return dest;
}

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
    if (core::BlockListHas(g_list, CefString(&parts.host).ToString()) ||
        (g_cookie_ready.load() && g_block_cookie_notices.load() &&
         core::BlockListHas(g_cookie_list, CefString(&parts.host).ToString()))) {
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
  const std::string cookie_rel = core::RuleFileById(manifest, "annoyances-cookies");
  if (!cookie_rel.empty()) {
    std::unordered_set<std::string> c_block, c_allow;
    std::string c_text;
    std::string c_path = dir + (cookie_rel[0] != '/' ? "/" : "") + cookie_rel;
    if (core::ReadFileUtf8Path(c_path, &c_text) &&
        core::CollectDnrDomains(c_text, &c_block, &c_allow)) {
      for (const std::string& d : c_allow) c_block.erase(d);
      g_cookie_list.domains = std::move(c_block);
      g_cookie_list.files_read = 1;
      g_cookie_ready.store(true);
    }
  }
  platform::Log("blocking: built-in list ready files=" +
                std::to_string(g_list.files_read) +
                " domains=" + std::to_string(g_list.domains.size()));
}

void SetCookieNoticeBlocking(bool enabled, bool startup) {
  g_block_cookie_notices.store(enabled);
  SyncUbolCookieNotices(enabled, startup);
}

bool CookieNoticeSyncBusy() { return IsUbolCookieSyncBusy(); }

void ShutdownUbolSync() { ShutdownUbolCookieSync(); }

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
  // Browser process only; first called while the command line is prepared.
  static const std::string dir = [] {
    const std::string installed = InstalledBlockerDir();
    if (installed.empty()) return installed;
    const std::string staged = StageBlocker(installed);
    if (!staged.empty()) return CanonicalUtf8(staged);
    platform::Log("blocking: could not copy uBlock Origin Lite into the profile; loading it in place");
    return CanonicalUtf8(installed);
  }();
  return dir;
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
