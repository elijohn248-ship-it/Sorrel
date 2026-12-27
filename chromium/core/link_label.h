// What the pill at the page's bottom corner says for the link under the
// pointer, and the address of the Translate Page command.
#ifndef BIRCH_CORE_LINK_LABEL_H_
#define BIRCH_CORE_LINK_LABEL_H_

#include <cstddef>
#include <string>

namespace birch::core {

// |url| is Chromium's canonical form (punycode host, percent-encoded path).
// The host always stays in view: a sign-in name before it ("https://bank.com@
// evil.example") is left out and a long address is cut at its end. A script
// address says only "javascript:", a data one "data:". Control characters
// never reach the label. At most |max| characters. "" shows nothing.
std::string LinkLabel(const std::string& url, size_t max);

// Google Translate's address for the public web page |url|, translated into
// |language| ("en"). "" for anything but http(s), a sign-in name in the
// address, or a host that only exists on this computer or network.
std::string TranslateUrl(const std::string& url, const std::string& language);

}  // namespace birch::core

#endif  // BIRCH_CORE_LINK_LABEL_H_
