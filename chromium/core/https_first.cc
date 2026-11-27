#include "core/https_first.h"

#include <vector>

namespace birch::core {

namespace {

std::string Lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return s;
}

bool EndsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool StartsWith(const std::string& s, const std::string& prefix) {
  return s.compare(0, prefix.size(), prefix) == 0;
}

bool IsTrackingName(const std::string& lowered, const std::string& host) {
  static const char* const kNames[] = {
      "fbclid",      "gclid",        "gclsrc",      "dclid",
      "gbraid",      "wbraid",       "msclkid",     "yclid",
      "twclid",      "ttclid",       "igshid",      "mc_eid",
      "mc_cid",      "_hsenc",       "_hsmi",       "__hssc",
      "__hstc",      "__hsfp",       "hsctatracking", "mkt_tok",
      "oly_enc_id",  "oly_anon_id",  "vero_id",     "vero_conv",
      "s_cid",       "_openstat",    "li_fat_id",   "rb_clickid",
      "srsltid",     "ml_subscriber", "ml_subscriber_hash"};
  for (const char* name : kNames) {
    if (lowered == name) {
      return true;
    }
  }
  for (const char* prefix : {"utm_", "pk_", "piwik_", "mtm_"}) {
    if (StartsWith(lowered, prefix)) {
      return true;
    }
  }
  if (lowered == "si") {
    std::string h = Lower(host);
    return EndsWith(h, "youtube.com") || EndsWith(h, "youtu.be") ||
           EndsWith(h, "spotify.com");
  }
  return false;
}

}  // namespace

std::optional<UrlParts> ParseUrlParts(const std::string& url) {
  size_t sep = url.find("://");
  if (sep == std::string::npos || sep == 0) {
    return std::nullopt;
  }
  UrlParts p;
  p.scheme = Lower(url.substr(0, sep));
  p.authority_start = sep + 3;
  p.authority_end = url.find_first_of("/?#", p.authority_start);
  if (p.authority_end == std::string::npos) {
    p.authority_end = url.size();
  }
  std::string authority =
      url.substr(p.authority_start, p.authority_end - p.authority_start);
  size_t at = authority.rfind('@');
  size_t host_from = at == std::string::npos ? 0 : at + 1;
  std::string hostport = authority.substr(host_from);
  size_t colon = std::string::npos;
  if (!hostport.empty() && hostport[0] == '[') {
    size_t close = hostport.find(']');
    if (close == std::string::npos) {
      return std::nullopt;
    }
    p.ipv6 = true;
    p.host = hostport.substr(1, close - 1);
    if (close + 1 < hostport.size() && hostport[close + 1] == ':') {
      colon = close + 1;
    }
  } else {
    colon = hostport.rfind(':');
    p.host = hostport.substr(0, colon);
  }
  if (colon != std::string::npos) {
    p.port = hostport.substr(colon + 1);
    p.port_start = p.authority_start + host_from + colon;
  }
  if (p.host.empty()) {
    return std::nullopt;
  }
  return p;
}

bool CanUpgradeHost(const std::string& url) {
  std::optional<UrlParts> p = ParseUrlParts(url);
  if (!p || p->ipv6) {
    return false;
  }
  std::string host = Lower(p->host);
  if (host.find('.') == std::string::npos) {
    return false;
  }
  if (!p->port.empty() && p->port != "80") {
    return false;
  }
  for (const char* suffix : {".local", ".localhost", ".test", ".internal",
                             ".lan", ".home", ".arpa", ".example",
                             ".invalid"}) {
    if (EndsWith(host, suffix)) {
      return false;
    }
  }
  bool digits_and_dots = true;
  for (char c : host) {
    if (!((c >= '0' && c <= '9') || c == '.')) {
      digits_and_dots = false;
      break;
    }
  }
  return !digits_and_dots;
}

std::optional<std::string> HttpsUpgrade(const std::string& url) {
  std::optional<UrlParts> p = ParseUrlParts(url);
  if (!p || p->scheme != "http" || !CanUpgradeHost(url)) {
    return std::nullopt;
  }
  std::string out = url;
  if (p->port == "80") {
    out.erase(p->port_start, 3);  // ":80"
  }
  return "https" + out.substr(4);  // "http" -> "https"
}

std::optional<std::string> CleanTrackingParameters(const std::string& url) {
  std::optional<UrlParts> p = ParseUrlParts(url);
  if (!p || (p->scheme != "http" && p->scheme != "https")) {
    return std::nullopt;
  }
  size_t q = url.find('?', p->authority_end);
  size_t hash = url.find('#', p->authority_end);
  if (q == std::string::npos || (hash != std::string::npos && hash < q)) {
    return std::nullopt;
  }
  size_t query_end = hash == std::string::npos ? url.size() : hash;
  std::string query = url.substr(q + 1, query_end - q - 1);
  std::vector<std::string> kept;
  bool removed = false;
  for (size_t pos = 0; pos <= query.size();) {
    size_t amp = query.find('&', pos);
    if (amp == std::string::npos) {
      amp = query.size();
    }
    std::string pair = query.substr(pos, amp - pos);
    std::string name = pair.substr(0, pair.find('='));
    if (!pair.empty() && IsTrackingName(Lower(name), p->host)) {
      removed = true;
    } else {
      kept.push_back(pair);
    }
    pos = amp + 1;
  }
  if (!removed) {
    return std::nullopt;
  }
  std::string rebuilt;
  for (size_t i = 0; i < kept.size(); i++) {
    rebuilt += (i ? "&" : "") + kept[i];
  }
  std::string out = url.substr(0, q);
  if (!rebuilt.empty()) {
    out += "?" + rebuilt;
  }
  return out + url.substr(query_end);
}

}  // namespace birch::core
