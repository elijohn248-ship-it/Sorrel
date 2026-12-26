// Downloads: saved straight into the Downloads folder (no dialog), under a
// free, safe file name. Chromium itself writes Windows' Mark of the Web
// (Zone.Identifier, ZoneId=3) and Linux's origin attributes; for a private
// window's download Aureo then removes the source and referrer addresses and
// keeps only "from the Internet", so nothing on disk records where a private
// download came from. Owner: wave-3 agent 8 (downloads list and Library).
#include "include/cef_download_handler.h"

#include <map>

#include "core/codec.h"
#include "engine/cef/internal.h"
#include "engine/engine.h"
#include "platform/platform.h"

namespace birch::engine {

namespace {

std::function<void(const DownloadEvent&)>& Listener() {
  static std::function<void(const DownloadEvent&)> listener;
  return listener;
}

std::function<void(const DownloadEvent&)>& Observer() {
  static std::function<void(const DownloadEvent&)> observer;
  return observer;
}

// Running downloads' cancel handles, by the engine's id (UI thread).
std::map<uint32_t, CefRefPtr<CefDownloadItemCallback>>& Cancels() {
  static std::map<uint32_t, CefRefPtr<CefDownloadItemCallback>> cancels;
  return cancels;
}

// The path each running download was given, by the engine's id, in lower case
// (Windows ignores case). Chromium creates the file a moment later, so a
// second download starting meanwhile can't see it on disk (UI thread).
std::map<uint32_t, std::string>& Promised() {
  static std::map<uint32_t, std::string> promised;
  return promised;
}

bool IsPromised(const std::string& path) {
  const std::string lower = core::ToLowerAscii(path);
  for (const auto& [id, taken] : Promised()) {
    if (taken == lower) return true;
  }
  return false;
}

// Keeps letters (any script), digits and . - _ ( ) space; anything that could
// form a path, a device name, a hidden file, or a BiDi/RTLO spoofing sequence
// is replaced or stripped.
std::string SafeFileName(const std::string& suggested) {
  std::string out;
  for (size_t i = 0; i < suggested.size();) {
    const unsigned char c = static_cast<unsigned char>(suggested[i]);
    if (c < 0x80) {
      bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' ||
                c == ' ' || c == '(' || c == ')';
      out += ok ? static_cast<char>(c) : '_';
      ++i;
      continue;
    }
    // Decode UTF-8 multi-byte sequence to strip C1 controls (U+0080-U+009F)
    // and Unicode BiDi override/isolate controls (RTLO spoofing).
    uint32_t cp = 0;
    size_t len = 1;
    if ((c & 0xE0) == 0xC0 && i + 1 < suggested.size()) {
      cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(suggested[i + 1]) & 0x3F);
      len = 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < suggested.size()) {
      cp = ((c & 0x0F) << 12) |
           ((static_cast<unsigned char>(suggested[i + 1]) & 0x3F) << 6) |
           (static_cast<unsigned char>(suggested[i + 2]) & 0x3F);
      len = 3;
    } else if ((c & 0xF8) == 0xF0 && i + 3 < suggested.size()) {
      cp = ((c & 0x07) << 18) |
           ((static_cast<unsigned char>(suggested[i + 1]) & 0x3F) << 12) |
           ((static_cast<unsigned char>(suggested[i + 2]) & 0x3F) << 6) |
           (static_cast<unsigned char>(suggested[i + 3]) & 0x3F);
      len = 4;
    }
    const bool is_ctrl = (cp >= 0x80 && cp <= 0x9F);
    const bool is_bidi = (cp >= 0x202A && cp <= 0x202E) ||
                         (cp >= 0x2066 && cp <= 0x2069) ||
                         cp == 0x200E || cp == 0x200F || cp == 0x061C;
    if (!is_ctrl && !is_bidi) {
      out.append(suggested, i, len);
    }
    i += len;
  }
  while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
    out.pop_back();  // Windows drops trailing dots and spaces
  }
  if (out.empty() || out[0] == '.') {
    out = "download" + out;
  }
  // Reserved Windows device names (CON, NUL, COM1, …) get a prefix.
  std::string stem = core::ToLowerAscii(out.substr(0, out.find('.')));
  for (const char* dev : {"con", "prn", "aux", "nul", "com1", "com2", "com3",
                          "com4", "com5", "com6", "com7", "com8", "com9",
                          "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6",
                          "lpt7", "lpt8", "lpt9"}) {
    if (stem == dev) {
      out = "_" + out;
      break;
    }
  }
  return out.substr(0, 200);
}

std::string Compact(const std::string& mark) {
  std::string out;
  for (char c : mark) {
    out += c == '\r' ? ' ' : (c == '\n' ? '|' : c);
  }
  return out;
}

}  // namespace

void SetDownloadListener(std::function<void(const DownloadEvent&)> listener) {
  Listener() = std::move(listener);
}

void SetDownloadObserver(std::function<void(const DownloadEvent&)> observer) {
  Observer() = std::move(observer);
}

bool CancelDownload(uint32_t id) {
  auto it = Cancels().find(id);
  if (it == Cancels().end()) return false;
  CefRefPtr<CefDownloadItemCallback> cancel = it->second;
  Cancels().erase(it);
  cancel->Cancel();
  return true;
}

bool HandleBeforeDownload(CefRefPtr<CefBrowser>, bool is_private,
                          CefRefPtr<CefDownloadItem> item,
                          const CefString& suggested_name,
                          CefRefPtr<CefBeforeDownloadCallback> callback) {
  ContinueDownload(is_private, item->GetId(), suggested_name.ToString(),
                   callback);
  return true;
}

void ContinueDownload(bool is_private, uint32_t id,
                      const std::string& suggested_name,
                      CefRefPtr<CefBeforeDownloadCallback> callback) {
  std::string dir = platform::DownloadsDir();
  core::MakeDirectories(dir);
  std::string path =
      platform::UniqueFilePath(dir, SafeFileName(suggested_name), IsPromised);
  Promised()[id] = core::ToLowerAscii(path);
  platform::Log("download: start id=" + std::to_string(id) +
                (is_private ? " private" : " normal") +
                " file=" + path.substr(dir.size()));
  callback->Continue(path, /*show_dialog=*/false);
  if (Observer()) {
    DownloadEvent ev;
    ev.id = id;
    ev.path = path;
    ev.started = true;
    ev.is_private = is_private;
    Observer()(ev);
  }
}

void HandleDownloadUpdated(bool is_private, CefRefPtr<CefDownloadItem> item,
                           CefRefPtr<CefDownloadItemCallback> cancel) {
  bool complete = item->IsComplete();
  bool failed = item->IsCanceled() || item->IsInterrupted();
  if (!complete && !failed) {
    if (cancel) Cancels()[item->GetId()] = cancel;
    if (Observer()) {
      DownloadEvent ev;
      ev.id = item->GetId();
      ev.path = item->GetFullPath().ToString();
      ev.running = true;
      ev.is_private = is_private;
      ev.bytes = item->GetReceivedBytes();
      ev.total = item->GetTotalBytes() > 0 ? item->GetTotalBytes() : 0;
      Observer()(ev);
    }
    return;
  }
  Cancels().erase(item->GetId());
  Promised().erase(item->GetId());
  DownloadEvent ev;
  ev.id = item->GetId();
  ev.path = item->GetFullPath().ToString();
  ev.complete = complete;
  ev.failed = failed && !complete;
  ev.is_private = is_private;
  ev.bytes = item->GetReceivedBytes();
  if (complete) {
    std::string mark = platform::ReadDownloadMark(ev.path);
#if defined(_WIN32)
    ev.mark_written_by_chromium = mark.find("ZoneId=3") != std::string::npos;
#else
    ev.mark_written_by_chromium = !mark.empty();
#endif
    platform::Log("motw: chromium-wrote=" +
                  std::string(ev.mark_written_by_chromium ? "yes" : "no") +
                  " stream=" + Compact(mark));
#if defined(_WIN32)
    if (!ev.mark_written_by_chromium && !is_private) {
      // Fallback: a download must never lose its Internet-zone mark.
      bool ok = platform::StripDownloadOrigin(ev.path);
      platform::Log(std::string("motw: fallback mark written=") +
                    (ok ? "yes" : "no"));
    }
#endif
    if (is_private) {
      bool ok = platform::StripDownloadOrigin(ev.path);
      platform::Log(std::string("motw: private origin stripped=") +
                    (ok ? "yes" : "no"));
    }
    ev.mark = platform::ReadDownloadMark(ev.path);
  }
  platform::Log("download: " + std::string(complete ? "complete" : "failed") +
                " id=" + std::to_string(ev.id) +
                " bytes=" + std::to_string(ev.bytes) +
                " mark=" + Compact(ev.mark));
  if (Observer()) {
    Observer()(ev);
  }
  if (Listener()) {
    Listener()(ev);
  }
}

}  // namespace birch::engine
