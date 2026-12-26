// aureo:// pages: Aureo's own welcome and error pages. Fixed HTML; nothing
// from a web page is ever placed into them (error pages carry only a reason
// word and a number, both re-checked here).
#include <algorithm>
#include <cstring>

#include "include/cef_parser.h"
#include "include/cef_resource_handler.h"
#include "include/cef_response.h"
#include "include/cef_scheme.h"

#include "core/model.h"
#include "engine/cef/internal.h"
#include "engine/engine.h"

namespace birch::engine {

namespace {

const char kStyle[] =
    "<style>body{font:15px/1.5 system-ui,sans-serif;margin:0;display:flex;"
    "min-height:100vh;align-items:center;justify-content:center;"
    "background:linear-gradient(135deg,#ece8ff,#e2f2f8);color:#1d1d24}"
    "main{max-width:34em;padding:2em}h1{font-weight:600}"
    "@media (prefers-color-scheme:dark){body{background:linear-gradient("
    "135deg,#24213a,#1b2a30);color:#ecebf2}}</style>";

std::string WelcomePage() {
  return std::string("<!doctype html><meta charset=utf-8>"
                     "<title>Welcome to Aureo</title>") +
         kStyle +
         "<main><h1>Welcome to Aureo</h1>"
         "<p>Search or enter an address at the top of the sidebar. "
         "Use Ctrl+T for a new tab, Ctrl+S to toggle sidebar auto-hide, "
         "and Ctrl+Shift+N for a private window.</p>"
         "<p>On Linux test builds, open <strong>Linux Test Updates</strong> "
         "from the sidebar’s actions menu to check for signed updates.</p>"
         "</main>";
}

// The site wanted a certificate and got none it accepts (the Mac's words).
// |code|: "117", or "m117" for Chromium's negative codes.
std::string ClientCertificatePage(const std::string& code) {
  const std::string shown = !code.empty() && code[0] == 'm' ? "-" + code.substr(1) : code;
  return std::string("<!doctype html><meta charset=utf-8>"
                     "<title>Smartcard or certificate needed</title>") +
         kStyle + "<body data-birch-error='clientcert' data-code='" + code +
         "'><main><h1>This site needs a smartcard or certificate</h1>"
         "<p>It asked for a certificate to prove who you are, usually from a "
         "smartcard such as a government ID badge, and closed the connection "
         "because it didn&rsquo;t get one it accepts. Your internet connection "
         "is working.</p>"
         "<p>If you have a smartcard, connect it and reload this page, or open "
         "it in a browser that is set up for the card. If you don&rsquo;t, look "
         "for another way to sign in on the site.</p>"
         "<p>Error " + shown + "</p></main>";
}

std::string ErrorPage(const std::string& reason, const std::string& code) {
  if (reason == "clientcert") return ClientCertificatePage(code);
  std::string what = "Aureo couldn't open this page.";
  if (reason == "cert") {
    what = "This site's security certificate isn't valid, so Aureo didn't "
           "open it.";
  } else if (reason == "crash") {
    what = "This page stopped working. Reload to try again.";
  }
  return std::string("<!doctype html><meta charset=utf-8>"
                     "<title>Can't open this page</title>") +
         kStyle + "<body data-birch-error='" + reason + "' data-code='" +
         code + "'><main><h1>Can't open this page</h1><p>" + what +
         "</p><p>Error " + code + "</p></main>";
}

// HTTPS-first's "not secure" page (spec/address-and-search.md ▸ HTTPS-first).
// |host| is already limited to [a-z0-9.-] and |nonce| to [a-f0-9-], so both
// are plain text in the HTML. Its two links are aureo:// addresses, which web
// pages can never navigate to (the scheme is display-isolated); the page's
// client acts on them only while this exact warning is the page showing
// (engine/cef/page.cc). No script runs here.
std::string InsecurePage(const std::string& host, const std::string& nonce) {
  const std::string shown = host.empty() ? std::string("This site") : host;
  return std::string("<!doctype html><meta charset=utf-8>"
                     "<title>Not secure</title>") +
         kStyle +
         "<style>.actions{display:flex;gap:.6em;margin-top:1.6em;"
         "flex-wrap:wrap}.actions a{padding:.5em 1.1em;border-radius:8px;"
         "text-decoration:none;font-weight:500}"
         "#back{background:#3b3850;color:#fff}"
         "#continue{color:inherit;border:1px solid rgba(127,127,140,.45)}"
         ".lock{font-size:2.2em;line-height:1;color:#d9822b}"
         "@media (prefers-color-scheme:dark){#back{background:#ecebf2;"
         "color:#1d1d24}}</style>"
         "<body data-birch-insecure='" + host + "'><main>"
         "<div class=lock aria-hidden=true>&#x1F513;</div>"
         "<h1>" + shown + " doesn't offer a secure connection</h1>"
         "<p>Aureo tried to open this site over HTTPS, but it didn't answer "
         "securely. If you continue, what you send and see on it can be read "
         "or changed by others on the network.</p>"
         "<div class=actions>"
         "<a id=back href='aureo://insecure/back?n=" + nonce + "'>Go Back</a>"
         "<a id=continue href='aureo://insecure/continue?n=" + nonce +
         "'>Continue to " + shown + "</a></div></main>";
}

// Only [a-z0-9.-], at most 253 characters (a host name).
std::string CleanHost(const std::string& in) {
  std::string out;
  for (char c : in) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '.') {
      out += c;
    }
  }
  return out.substr(0, 253);
}

// Only [a-z0-9-], at most 32 characters.
std::string Clean(const std::string& in) {
  std::string out;
  for (char c : in) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') {
      out += c;
    }
  }
  return out.substr(0, 32);
}

std::string QueryValue(const std::string& query, const std::string& key) {
  for (size_t pos = 0; pos <= query.size();) {
    size_t end = query.find('&', pos);
    if (end == std::string::npos) {
      end = query.size();
    }
    std::string pair = query.substr(pos, end - pos);
    if (pair.rfind(key + "=", 0) == 0) {
      return pair.substr(key.size() + 1);
    }
    pos = end + 1;
  }
  return std::string();
}

class StringHandler : public CefResourceHandler {
 public:
  StringHandler(std::string body, int status)
      : body_(std::move(body)), status_(status) {}

  bool Open(CefRefPtr<CefRequest>, bool& handle_request,
            CefRefPtr<CefCallback>) override {
    handle_request = true;
    return true;
  }
  void GetResponseHeaders(CefRefPtr<CefResponse> response,
                          int64_t& response_length, CefString&) override {
    response->SetStatus(status_);
    response->SetMimeType("text/html");
    response->SetCharset("utf-8");
    response->SetHeaderByName("Content-Security-Policy",
                              "default-src 'none'; style-src 'unsafe-inline'",
                              true);
    response_length = static_cast<int64_t>(body_.size());
  }
  bool Read(void* data_out, int bytes_to_read, int& bytes_read,
            CefRefPtr<CefResourceReadCallback>) override {
    size_t left = body_.size() - offset_;
    size_t n = std::min(left, static_cast<size_t>(std::max(bytes_to_read, 0)));
    if (n == 0) {
      bytes_read = 0;
      return false;  // done
    }
    std::memcpy(data_out, body_.data() + offset_, n);
    offset_ += n;
    bytes_read = static_cast<int>(n);
    return true;
  }
  void Cancel() override {}

 private:
  std::string body_;
  int status_;
  size_t offset_ = 0;
  IMPLEMENT_REFCOUNTING(StringHandler);
};

class BirchSchemeFactory : public CefSchemeHandlerFactory {
 public:
  CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser>,
                                       CefRefPtr<CefFrame>, const CefString&,
                                       CefRefPtr<CefRequest> request) override {
    CefURLParts parts;
    if (!CefParseURL(request->GetURL(), parts)) {
      return new StringHandler("Not found", 404);
    }
    std::string name = CefString(&parts.host).ToString();
    if (!core::bundled_page::PlainNameAllowed(name)) {
      return new StringHandler("Not found", 404);
    }
    if (name == "welcome") {
      return new StringHandler(WelcomePage(), 200);
    }
    if (name == "insecure") {
      // Only the page itself; /continue and /back are actions the page's
      // client takes (or refuses) before any request is made.
      std::string path = CefString(&parts.path).ToString();
      if (path != "/" && !path.empty()) {
        return new StringHandler("<!doctype html><title>Not found</title>",
                                 404);
      }
      std::string query = CefString(&parts.query).ToString();
      return new StringHandler(
          InsecurePage(CleanHost(QueryValue(query, "host")),
                       Clean(QueryValue(query, "n"))),
          200);
    }
    if (name == "error") {
      std::string query = CefString(&parts.query).ToString();
      return new StringHandler(
          ErrorPage(Clean(QueryValue(query, "reason")),
                    Clean(QueryValue(query, "code"))),
          200);
    }
    return new StringHandler("<!doctype html><title>Not found</title>", 404);
  }

 private:
  IMPLEMENT_REFCOUNTING(BirchSchemeFactory);
};

}  // namespace

void RegisterBirchSchemeName(CefRawPtr<CefSchemeRegistrar> registrar) {
  registrar->AddCustomScheme("aureo", CEF_SCHEME_OPTION_STANDARD |
                                          CEF_SCHEME_OPTION_SECURE |
                                          CEF_SCHEME_OPTION_DISPLAY_ISOLATED);
}

void RegisterBirchSchemeHandler(CefRefPtr<CefRequestContext> context) {
  static CefRefPtr<CefSchemeHandlerFactory> factory = new BirchSchemeFactory();
  if (context) {
    context->RegisterSchemeHandlerFactory("aureo", "", factory);
  } else {
    CefRegisterSchemeHandlerFactory("aureo", "", factory);
  }
}

std::string ErrorPageUrl(const std::string& reason, int code) {
  return "aureo://error/?reason=" + Clean(reason) + "&code=" +
         (code < 0 ? "m" + std::to_string(-code) : std::to_string(code));
}

bool IsErrorPageUrl(const std::string& url) {
  return url.rfind("aureo://error", 0) == 0;
}

std::string InsecurePageUrl(const std::string& host, const std::string& nonce) {
  return "aureo://insecure/?host=" + CleanHost(host) + "&n=" + Clean(nonce);
}

}  // namespace birch::engine
