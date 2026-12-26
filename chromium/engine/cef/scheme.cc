// aureo:// pages: Aureo's own welcome and error pages. Fixed HTML; nothing
// from a web page is ever placed into them (error pages carry only a reason
// word, a number, the site's host and a nonce, all re-checked here).
#include <algorithm>
#include <cstdlib>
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

// The buttons of the warning and error pages.
const char kActionsStyle[] =
    "<style>.actions{display:flex;gap:.6em;margin-top:1.6em;"
    "flex-wrap:wrap}.actions a{padding:.5em 1.1em;border-radius:8px;"
    "text-decoration:none;font-weight:500}"
    ".primary{background:#3b3850;color:#fff}"
    ".secondary{color:inherit;border:1px solid rgba(127,127,140,.45)}"
    ".code{opacity:.65;font-size:.87em}"
    "@media (prefers-color-scheme:dark){.primary{background:#ecebf2;"
    "color:#1d1d24}}</style>";

// Chromium's names for the failures people meet, each with what to say.
struct NetError {
  int code;
  const char* name;
  const char* text;  // after the site's name
};
const NetError kNetErrors[] = {
    {-7, "ERR_TIMED_OUT", " took too long to answer."},
    {-10, "ERR_ACCESS_DENIED", " could not be opened: access was denied."},
    {-15, "ERR_SOCKET_NOT_CONNECTED", " ended the connection."},
    {-20, "ERR_BLOCKED_BY_CLIENT", " was blocked by Aureo or an extension."},
    {-21, "ERR_NETWORK_CHANGED", " did not load because the network changed."},
    {-27, "ERR_BLOCKED_BY_RESPONSE", " does not allow this page to be shown here."},
    {-100, "ERR_CONNECTION_CLOSED", " ended the connection without answering."},
    {-101, "ERR_CONNECTION_RESET", " ended the connection."},
    {-102, "ERR_CONNECTION_REFUSED", " refused the connection."},
    {-104, "ERR_CONNECTION_FAILED", " could not be reached."},
    {-105, "ERR_NAME_NOT_RESOLVED", " could not be found. Check the address for a typing mistake."},
    {-106, "ERR_INTERNET_DISCONNECTED", " did not load because this computer is not connected to the internet."},
    {-107, "ERR_SSL_PROTOCOL_ERROR", " did not offer a working secure connection."},
    {-108, "ERR_ADDRESS_INVALID", " has an address that does not work."},
    {-109, "ERR_ADDRESS_UNREACHABLE", " could not be reached."},
    {-113, "ERR_SSL_VERSION_OR_CIPHER_MISMATCH", " only offers an outdated kind of secure connection."},
    {-117, "ERR_BAD_SSL_CLIENT_AUTH_CERT", " did not accept the certificate it was given."},
    {-118, "ERR_CONNECTION_TIMED_OUT", " took too long to answer."},
    {-130, "ERR_PROXY_CONNECTION_FAILED", " did not load because the proxy server could not be reached."},
    {-137, "ERR_NAME_RESOLUTION_FAILED", " could not be found. Check the internet connection."},
    {-138, "ERR_NETWORK_ACCESS_DENIED", " did not load because network access was denied."},
    {-200, "ERR_CERT_COMMON_NAME_INVALID", ""},
    {-201, "ERR_CERT_DATE_INVALID", ""},
    {-202, "ERR_CERT_AUTHORITY_INVALID", ""},
    {-206, "ERR_CERT_REVOKED", ""},
    {-207, "ERR_CERT_INVALID", ""},
    {-208, "ERR_CERT_WEAK_SIGNATURE_ALGORITHM", ""},
    {-300, "ERR_INVALID_URL", " has an address that is not valid."},
    {-310, "ERR_TOO_MANY_REDIRECTS", " redirected too many times."},
    {-312, "ERR_UNSAFE_PORT", " uses a port that is not allowed for websites."},
    {-320, "ERR_INVALID_RESPONSE", " sent an answer that is not valid."},
    {-324, "ERR_EMPTY_RESPONSE", " did not send any data."},
    {-337, "ERR_HTTP2_PROTOCOL_ERROR", " sent an answer that is not valid."},
    {-338, "ERR_INVALID_AUTH_CREDENTIALS", " needs a name and password."},
    {-356, "ERR_QUIC_PROTOCOL_ERROR", " sent an answer that is not valid."},
    {-400, "ERR_CACHE_MISS", " needs the form to be sent again."},
};

// |code| is "102" or, for Chromium's negative codes, "m102" (Clean keeps no
// sign). |host| is limited to [a-z0-9.-] and |nonce| to [a-z0-9-], so both
// are plain text in the HTML. Try Again is an aureo:// address, honoured by
// the page's client only while this exact error is showing. No script runs.
std::string ErrorPage(const std::string& reason, const std::string& code,
                      const std::string& host, const std::string& nonce) {
  const bool negative = !code.empty() && code[0] == 'm';
  const int number = (negative ? -1 : 1) * std::atoi(code.c_str() + (negative ? 1 : 0));
  const std::string site = host.empty() ? std::string("This site") : host;
  std::string what = site + " could not be opened.";
  std::string shown = "Error " + std::to_string(number);
  std::string heading = "Aureo can&rsquo;t open this page";
  std::string title = "Can't open this page";
  for (const NetError& e : kNetErrors) {
    if (e.code != number || reason == "crash") continue;
    shown = std::string(e.name) + " (" + std::to_string(number) + ")";
    if (*e.text) what = site + e.text;
  }
  if (reason == "cert") {
    what = "The security certificate of " + (host.empty() ? "this site" : host) +
           " isn&rsquo;t valid, so Aureo didn&rsquo;t open it.";
  } else if (reason == "clientcert") {
    // The site wanted a certificate and got none it accepts (the Mac's words).
    title = "Smartcard or certificate needed";
    heading = "This site needs a smartcard or certificate";
    what = "It asked for a certificate to prove who you are, usually from a smartcard such as a "
           "government ID badge, and closed the connection because it didn&rsquo;t get one it "
           "accepts. Your internet connection is working.</p><p>If you have a smartcard, connect "
           "it and try again, or open the page in a browser that is set up for the card. If you "
           "don&rsquo;t, look for another way to sign in on the site.";
  } else if (reason == "crash") {
    heading = "This page stopped working";
    what = "Something went wrong while showing " + (host.empty() ? "this page" : host) + ".";
    shown.clear();
  }
  std::string html =
      std::string("<!doctype html><meta charset=utf-8>"
                  "<title>") + title + "</title>" +
      kStyle + kActionsStyle + "<body data-birch-error='" + reason + "' data-code='" + code +
      "'><main><h1>" + heading + "</h1><p>" + what + "</p>";
  if (!nonce.empty()) {
    html += "<div class=actions><a id=retry class=primary href='aureo://error/retry?n=" + nonce +
            "'>Try Again</a></div>";
  }
  if (!shown.empty()) html += "<p class=code>" + shown + "</p>";
  return html + "</main>";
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
         kStyle + kActionsStyle +
         "<style>.lock{font-size:2.2em;line-height:1;color:#d9822b}</style>"
         "<body data-birch-insecure='" + host + "'><main>"
         "<div class=lock aria-hidden=true>&#x1F513;</div>"
         "<h1>" + shown + " doesn't offer a secure connection</h1>"
         "<p>Aureo tried to open this site over HTTPS, but it didn't answer "
         "securely. If you continue, what you send and see on it can be read "
         "or changed by others on the network.</p>"
         "<div class=actions>"
         "<a id=back class=primary href='aureo://insecure/back?n=" + nonce + "'>Go Back</a>"
         "<a id=continue class=secondary href='aureo://insecure/continue?n=" + nonce +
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
      std::string path = CefString(&parts.path).ToString();
      if (path != "/" && !path.empty()) {  // /retry is the client's to take
        return new StringHandler("<!doctype html><title>Not found</title>",
                                 404);
      }
      std::string query = CefString(&parts.query).ToString();
      return new StringHandler(
          ErrorPage(Clean(QueryValue(query, "reason")),
                    Clean(QueryValue(query, "code")),
                    CleanHost(QueryValue(query, "host")),
                    Clean(QueryValue(query, "n"))),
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

std::string ErrorPageUrl(const std::string& reason, int code,
                         const std::string& host, const std::string& nonce) {
  return "aureo://error/?reason=" + Clean(reason) + "&code=" +
         (code < 0 ? "m" + std::to_string(-code) : std::to_string(code)) +
         "&host=" + CleanHost(host) + "&n=" + Clean(nonce);
}

bool IsErrorPageUrl(const std::string& url) {
  return url.rfind("aureo://error", 0) == 0;
}

std::string InsecurePageUrl(const std::string& host, const std::string& nonce) {
  return "aureo://insecure/?host=" + CleanHost(host) + "&n=" + Clean(nonce);
}

}  // namespace birch::engine
