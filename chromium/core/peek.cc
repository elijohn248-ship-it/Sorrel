#include "core/peek.h"

#include "core/codec.h"
#include "core/site.h"

namespace birch::core::peek {

namespace {

std::string SchemeOf(const std::string& url) {
  size_t colon = url.find(':');
  if (colon == std::string::npos || colon == 0) return std::string();
  std::string scheme;
  for (size_t i = 0; i < colon; ++i) {
    char c = url[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
    if (!ok) return std::string();
    scheme.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
  }
  return scheme;
}

// Schemes a page may navigate to itself; any other asks to open an app.
bool IsBrowserScheme(const std::string& s) {
  return s == "http" || s == "https" || s == "about" || s == "blob" ||
         s == "data" || s == "file" || s == "javascript" ||
         s == "chrome-extension";
}

std::string ReplaceAll(std::string text, const std::string& from, const std::string& to) {
  size_t at = 0;
  while ((at = text.find(from, at)) != std::string::npos) {
    text.replace(at, from.size(), to);
    at += to.size();
  }
  return text;
}

}  // namespace

Outcome Decide(const Input& in) {
  const std::string scheme = SchemeOf(in.link);
  // 1. Another app's scheme: ask (security-invariants.md); not a preview.
  if (!IsBrowserScheme(scheme)) return Outcome::kAskOtherApp;
  const bool web = scheme == "http" || scheme == "https";
  // 2. Only a clicked http(s) link can be previewed.
  if (in.navigation != Navigation::kLinkClick || !web) return Outcome::kNavigate;
  // 3. Command- or middle-click: a background tab (a private window opens
  //    another private window instead; the window decides that).
  if (in.modifier == Modifier::kCommand || in.modifier == Modifier::kMiddle) {
    return Outcome::kBackgroundTab;
  }
  // 4. Mini windows and Peek pages itself never preview.
  if (!in.page_is_a_tab) return Outcome::kNavigate;
  // 5. Shift-click always previews.
  if (in.modifier == Modifier::kShift) return Outcome::kPeek;
  // 6. Search results open in the tab.
  std::vector<std::string> excluded = in.excluded_sites;
  if (std::optional<std::string> engine =
          UrlHost(ReplaceAll(in.search_engine_url, "%s", "x"))) {
    excluded.push_back(*engine);
  }
  const std::optional<std::string> page_host =
      in.page_url ? UrlHost(*in.page_url) : std::nullopt;
  if (SiteHostIsIn(page_host, excluded)) return Outcome::kNavigate;
  // 7. Settings.
  if (!(in.peek_links_from_all_tabs ||
        (in.peek_links_from_pinned_tabs && in.pinned_or_favorite))) {
    return Outcome::kNavigate;
  }
  // 8. "Here": the page's host, else a pinned tab's saved address.
  std::optional<std::string> here = page_host;
  if (!here && in.pinned_url) here = UrlHost(*in.pinned_url);
  const std::optional<std::string> there = UrlHost(in.link);
  if (!here || !there) return Outcome::kNavigate;
  // 9. A different website previews; the same one stays in the tab.
  return SiteSame(here, there) ? Outcome::kNavigate : Outcome::kPeek;
}

const char* OutcomeName(Outcome outcome) {
  switch (outcome) {
    case Outcome::kPeek: return "peek";
    case Outcome::kNavigate: return "navigate";
    case Outcome::kBackgroundTab: return "background tab";
    case Outcome::kAskOtherApp: return "ask to open another app";
  }
  return "navigate";
}

std::optional<std::string> LaunchLink(const std::string& argument) {
  if (argument.empty() || argument.size() > 4096) return std::nullopt;
  for (unsigned char c : argument) {
    if (c <= 0x20 || c == 0x7F) return std::nullopt;
  }
  const std::string scheme = SchemeOf(argument);
  if (scheme != "http" && scheme != "https") return std::nullopt;
  if (!UrlHost(argument)) return std::nullopt;
  return argument;
}

std::optional<std::string> LaunchTarget(const std::string& argument) {
  if (auto link = LaunchLink(argument)) return link;
  if (argument.size() > 4096 || SchemeOf(argument) != "file") return std::nullopt;
  for (unsigned char c : argument) {
    if (c <= 0x20 || c == 0x7F || c == '\\') return std::nullopt;
  }
  // No host, and no second one hidden in the path (file:////server/...).
  std::string rest = argument.substr(5);
  if (rest.rfind("//localhost/", 0) == 0) rest.erase(2, 9);
  if (rest.rfind("///", 0) != 0 || rest.rfind("////", 0) == 0) return std::nullopt;
  std::string path = rest.substr(2, rest.find_first_of("?#") - 2);
  if (path.find("%00") != std::string::npos) return std::nullopt;
  for (char& c : path) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  for (const std::string end : {".html", ".htm", ".xhtml"}) {
    if (path.size() > end.size() + 1 && path.ends_with(end) &&
        path[path.size() - end.size() - 1] != '/') {
      return "file:" + rest;
    }
  }
  return std::nullopt;
}

}  // namespace birch::core::peek
