// Things a page has to ask the person about (spec/security-invariants.md
// S3, S11, S13, S14; the Mac's Web.swift "Other apps", "Downloads", "Dialogs",
// requestMediaCapturePermissionFor and askForLocation): opening another app,
// a download the person didn't click for, from a page's second JavaScript
// dialog on "Don't let this page show more dialogs", and the camera,
// microphone or location. Engine-free: engine/cef/page.cc decides WHEN to ask and holds
// CEF's callbacks; ui/sidebar/asks_host.cc shows the card; this file holds
// the rules that need no engine and builds the card's JSON (app -> UI).
//
// Nothing here comes from page-supplied text except the dialog's message,
// which is only ever shown as text (UI pages put it in with textContent).
#ifndef BIRCH_CORE_ASKS_H_
#define BIRCH_CORE_ASKS_H_

#include <map>
#include <set>
#include <string>

namespace birch::core::asks {

// kSignIn: a website's own sign-in (HTTP Basic, Digest, NTLM). kClose: the
// window's question before it closes with downloads still running.
enum class Kind { kOpenApp, kDownload, kDialog, kPermission, kSignIn, kClose };

// One question for the sidebar card. |id| is an Aureo-made UUID; the card's
// answer must carry it back, and only the id the host showed is accepted.
struct Request {
  std::string id;
  Kind kind = Kind::kOpenApp;
  std::string site;         // the page's real host (punycode), "" if none
  std::string scheme;       // kOpenApp: "zoommtg"
  std::string file_name;    // kDownload: the name it is saved as, shortened
  std::string dialog;       // kDialog: "alert", "confirm", "prompt", "leave" or
                            // "reload" (unsaved changes); kSignIn: "again"
                            // after a name or password the site refused
  std::string message;      // kDialog: the page's text (shown as text only);
                            // kSignIn: the site's realm
  std::string default_text; // kDialog prompt: the field's starting text
  bool can_silence = false; // kDialog, second dialog on
  bool remembers = true;    // false in private windows: asks every time
  // kPermission: |site| is the host that asks (the frame's origin), |top| the
  // page's host when that is a different one ("" if the same), |what| one of
  // "camera", "microphone", "camera and microphone", "location".
  // kSignIn: "plain" when the password would travel unencrypted, "secure"
  // otherwise. kClose: "private" for a private window's downloads.
  std::string what;
  std::string top;
  int count = 0;  // kClose: how many downloads are running
};

// The three wordings of the Mac's media question, in order of the bits.
// |camera| / |microphone| say what the page asked for; "" if neither.
std::string MediaWhat(bool camera, bool microphone);
// Who asked, embedded in which page, for what: the key a camera/microphone
// answer is remembered under until Aureo quits. |origin| is scheme://host:port
// of the asking frame, |top| the page's host (the Mac's mediaGrants key).
std::string MediaKey(const std::string& origin, const std::string& top,
                     const std::string& what);

// A scheme that may be opened without asking when the person clicked a link
// to it: mailto, tel, sms, facetime (the Mac's quietExternalSchemes).
bool QuietWhenClicked(const std::string& scheme);
// Lowercase letters, digits and + - . only, starting with a letter, ≤ 32.
bool ValidScheme(const std::string& scheme);
// |text| cut to at most |max_bytes| on a character boundary, control
// characters (except newline) dropped.
std::string Shorten(const std::string& text, size_t max_bytes);

// What the person already said yes to, until Aureo quits. Memory only, never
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
  // Camera/microphone: yes and no are both remembered (the Mac's
  // mediaGrants). Location is never remembered, so it has no entry here.
  // Returns 1 allowed, 0 refused, -1 not asked yet.
  int Media(const std::string& key) const {
    auto it = media_.find(key);
    return it == media_.end() ? -1 : (it->second ? 1 : 0);
  }
  void RememberMedia(const std::string& key, bool allowed) { media_[key] = allowed; }

 private:
  std::set<std::string> apps_, downloads_;
  std::map<std::string, bool> media_;
};

// {"id":…,"kind":"app|download|dialog|permission","site":…,…}: the card's content.
std::string RequestJson(const Request& request);

}  // namespace birch::core::asks

#endif  // BIRCH_CORE_ASKS_H_
