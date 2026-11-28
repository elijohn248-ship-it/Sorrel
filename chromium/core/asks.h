// Things a page has to ask the person about (spec/security-invariants.md
// S11, S13, S14; the Mac's Web.swift "Other apps", "Downloads", "Dialogs"):
// opening another app, a download the person didn't click for, and from a
// page's second JavaScript dialog on, "Don't let this page show more
// dialogs". Engine-free: engine/cef/page.cc decides WHEN to ask and holds
// CEF's callbacks; ui/sidebar/asks_host.cc shows the card; this file holds
// the rules that need no engine and builds the card's JSON (app -> UI).
//
// Nothing here comes from page-supplied text except the dialog's message,
// which is only ever shown as text (UI pages put it in with textContent).
#ifndef BIRCH_CORE_ASKS_H_
#define BIRCH_CORE_ASKS_H_

#include <set>
#include <string>

namespace birch::core::asks {

enum class Kind { kOpenApp, kDownload, kDialog };

// One question for the sidebar card. |id| is a Birch-made UUID; the card's
// answer must carry it back, and only the id the host showed is accepted.
struct Request {
  std::string id;
  Kind kind = Kind::kOpenApp;
  std::string site;         // the page's real host (punycode), "" if none
  std::string scheme;       // kOpenApp: "zoommtg"
  std::string file_name;    // kDownload: the suggested name, shortened
  std::string dialog;       // kDialog: "alert", "confirm" or "prompt"
  std::string message;      // kDialog: the page's text (shown as text only)
  std::string default_text; // kDialog prompt: the field's starting text
  bool can_silence = false; // kDialog, second dialog on
  bool remembers = true;    // false in private windows: asks every time
};

// A scheme that may be opened without asking when the person clicked a link
// to it: mailto, tel, sms, facetime (the Mac's quietExternalSchemes).
bool QuietWhenClicked(const std::string& scheme);
// Lowercase letters, digits and + - . only, starting with a letter, ≤ 32.
bool ValidScheme(const std::string& scheme);
// |text| cut to at most |max_bytes| on a character boundary, control
// characters (except newline) dropped.
std::string Shorten(const std::string& text, size_t max_bytes);

// What the person already said yes to, until Birch quits. Memory only, never
// saved; a private window neither reads nor writes it (so the engine keeps
// private pages away from this object).
class Grants {
 public:
  bool HasApp(const std::string& site, const std::string& scheme) const {
    return apps_.count(site + "|" + scheme) > 0;
  }
  void AllowApp(const std::string& site, const std::string& scheme) {
    apps_.insert(site + "|" + scheme);
  }
  bool HasDownload(const std::string& site) const {
    return downloads_.count(site) > 0;
  }
  void AllowDownload(const std::string& site) { downloads_.insert(site); }

 private:
  std::set<std::string> apps_, downloads_;
};

// {"id":…,"kind":"app|download|dialog","site":…,…}: the card's content.
std::string RequestJson(const Request& request);

}  // namespace birch::core::asks

#endif  // BIRCH_CORE_ASKS_H_
