#include "core/link_label.h"

#include <cctype>
#include <optional>

#include "core/https_first.h"

namespace birch::core {

namespace {

std::string Cut(const std::string& text, size_t max) {
  if (text.size() <= max) return text;
  if (max < 4) return std::string();
  size_t end = max - 1;
  // Never half a UTF-8 character.
  while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
  return text.substr(0, end) + "\xE2\x80\xA6";
}

std::string Encode(const std::string& text) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (char raw : text) {
    const unsigned char c = static_cast<unsigned char>(raw);
    if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
      out += raw;
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 15];
    }
  }
  return out;
}

}  // namespace

std::string LinkLabel(const std::string& url, size_t max) {
  const size_t colon = url.find(':');
  if (colon == std::string::npos || colon == 0) return std::string();
  for (char c : url) {
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) return std::string();
  }
  const std::string scheme = url.substr(0, colon);
  if (scheme == "javascript" || scheme == "data" || scheme == "blob") return scheme + ":";
  if (scheme != "http" && scheme != "https") return Cut(url, max);
  std::optional<UrlParts> parts = ParseUrlParts(url);
  if (!parts) return std::string();
  const std::string authority =
      url.substr(parts->authority_start, parts->authority_end - parts->authority_start);
  const size_t at = authority.rfind('@');
  const std::string host = at == std::string::npos ? authority : authority.substr(at + 1);
  std::string rest = url.substr(parts->authority_end);
  if (rest == "/") rest.clear();
  // A host longer than the pill keeps its end, the part that says whose it is.
  const std::string start = scheme + "://";
  if (start.size() + host.size() > max && max > start.size() + 4) {
    return start + "\xE2\x80\xA6" + host.substr(host.size() - (max - start.size() - 1));
  }
  return Cut(start + host + rest, max);
}

std::string TranslateUrl(const std::string& url, const std::string& language) {
  std::optional<UrlParts> parts = ParseUrlParts(url);
  if (!parts || (parts->scheme != "http" && parts->scheme != "https")) return std::string();
  const std::string authority =
      url.substr(parts->authority_start, parts->authority_end - parts->authority_start);
  if (authority.find('@') != std::string::npos) return std::string();
  // Google can only fetch a public site; a local name never leaves.
  if (parts->ipv6 || !CanUpgradeHost("http://" + parts->host + "/")) return std::string();
  const std::string page = url.substr(0, url.find('#'));
  return "https://translate.google.com/translate?sl=auto&tl=" + Encode(language) +
         "&u=" + Encode(page);
}

}  // namespace birch::core
