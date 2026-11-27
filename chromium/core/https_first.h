// HTTPS-first and tracking-parameter removal: which addresses Birch upgrades
// or cleans before loading them. Engine-free. Spec:
// spec/address-and-search.md ▸ "HTTPS-first" and "URL cleaning"; fixtures:
// spec/fixtures/https-first.json and url-cleaner.json. The engine applies
// these to main-frame GET navigations (engine/cef/page.cc).
#ifndef BIRCH_CORE_HTTPS_FIRST_H_
#define BIRCH_CORE_HTTPS_FIRST_H_

#include <optional>
#include <string>

namespace birch::core {

// The scheme/host/port parts of an absolute URL ("scheme://authority…").
// |host| keeps its case and loses IPv6 brackets ("[::1]" -> "::1"); |port|
// is the explicit port text ("" when none). nullopt without "://" or host.
struct UrlParts {
  std::string scheme;     // lowercased
  std::string host;
  std::string port;
  bool ipv6 = false;
  size_t authority_start = 0;  // index just after "://"
  size_t authority_end = 0;    // index of the first '/', '?' or '#' (or size)
  size_t port_start = 0;       // index of ':' before the port (0 when none)
};
std::optional<UrlParts> ParseUrlParts(const std::string& url);

// Engine.canUpgrade: the host has a dot; no explicit port other than 80; not
// a local/reserved name (.local .localhost .test .internal .lan .home .arpa
// .example .invalid); not an IPv6 or all-digits-and-dots IPv4 literal.
bool CanUpgradeHost(const std::string& url);

// The https:// address Birch tries instead of |url|, or nullopt when |url|
// isn't http:// or can't be upgraded. Same URL with the scheme changed and an
// explicit ":80" removed.
std::optional<std::string> HttpsUpgrade(const std::string& url);

// URLCleaner: |url| without tracking parameters, or nullopt when nothing was
// removed (load unchanged). Only http(s) URLs with a query. Names compare
// lowercased and still percent-encoded; empty pairs, order, encoding and the
// fragment are kept byte for byte.
std::optional<std::string> CleanTrackingParameters(const std::string& url);

}  // namespace birch::core

#endif  // BIRCH_CORE_HTTPS_FIRST_H_
