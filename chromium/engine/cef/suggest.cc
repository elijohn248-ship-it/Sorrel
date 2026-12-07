// Cookie-less search suggestions fetcher via the normal profile's network
// context (CefURLRequest). Never sends or stores cookies and never caches.
#include "engine/engine.h"

#include <memory>
#include <string>

#include "include/cef_request.h"
#include "include/cef_response.h"
#include "include/cef_urlrequest.h"

#include "core/codec.h"
#include "engine/cef/internal.h"
#include "platform/platform.h"

namespace birch::engine {

namespace {

constexpr size_t kMaxSuggestBytes = 64 * 1024;
constexpr int64_t kSuggestTimeoutMs = 4000;

bool AllowedSuggestUrl(const std::string& url) {
  if (core::StartsWithNoCase(url, "https://")) return true;
  return platform::IsTestRun() && core::StartsWithNoCase(url, "http://");
}

class RequestImpl;

class UrlClient : public CefURLRequestClient {
 public:
  explicit UrlClient(std::function<void(const std::string&)> on_done)
      : on_done_(std::move(on_done)) {}

  void Detach() {
    detached_ = true;
    on_done_ = nullptr;
  }

  void OnRequestComplete(CefRefPtr<CefURLRequest> request) override {
    if (detached_ || finished_) return;
    finished_ = true;
    const bool ok = request &&
                    request->GetRequestStatus() == UR_SUCCESS &&
                    request->GetResponse() &&
                    request->GetResponse()->GetStatus() == 200;
    auto cb = std::move(on_done_);
    on_done_ = nullptr;
    if (cb) {
      std::string out = ok ? std::move(body_) : std::string();
      PostUI([cb = std::move(cb), out = std::move(out)]() mutable {
        cb(out);
      });
    }
  }

  void OnUploadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}
  void OnDownloadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}

  void OnDownloadData(CefRefPtr<CefURLRequest> request, const void* data,
                      size_t data_length) override {
    if (detached_ || finished_ || !data || data_length == 0) return;
    if (body_.size() + data_length > kMaxSuggestBytes) {
      finished_ = true;
      auto cb = std::move(on_done_);
      on_done_ = nullptr;
      if (request) request->Cancel();
      if (cb) PostUI([cb = std::move(cb)]() { cb(std::string()); });
      return;
    }
    body_.append(static_cast<const char*>(data), data_length);
  }

  bool GetAuthCredentials(bool, const CefString&, int, const CefString&,
                          const CefString&,
                          CefRefPtr<CefAuthCallback>) override {
    return false;
  }

  bool finished() const { return finished_; }

 private:
  bool detached_ = false;
  bool finished_ = false;
  std::string body_;
  std::function<void(const std::string&)> on_done_;
  IMPLEMENT_REFCOUNTING(UrlClient);
};

class RequestImpl : public SuggestionRequest {
 public:
  RequestImpl(const std::string& url,
              std::function<void(const std::string& body)> done)
      : alive_(std::make_shared<bool>(true)) {
    CefRefPtr<CefRequest> req = CefRequest::Create();
    req->SetURL(url);
    req->SetMethod("GET");
    // No UR_FLAG_ALLOW_STORED_CREDENTIALS: cookies are neither sent nor saved.
    req->SetFlags(UR_FLAG_DISABLE_CACHE | UR_FLAG_NO_RETRY_ON_5XX |
                  UR_FLAG_STOP_ON_REDIRECT);
    client_ = new UrlClient([alive = alive_, done = std::move(done)](
                                const std::string& body) {
      if (!*alive) return;
      *alive = false;
      done(body);
    });
    cef_request_ =
        CefURLRequest::Create(req, client_, Profile::Normal()->context());
    if (!cef_request_) {
      *alive_ = false;
      client_->Detach();
      PostUI([done] { done(std::string()); });
      return;
    }
    PostUI(
        [this, alive = alive_] {
          if (*alive) Cancel();
        },
        kSuggestTimeoutMs);
  }

  ~RequestImpl() override { Cancel(); }

  void Cancel() override {
    *alive_ = false;
    const bool active = client_ && !client_->finished();
    if (client_) {
      client_->Detach();
      client_ = nullptr;
    }
    if (cef_request_) {
      if (active) cef_request_->Cancel();
      cef_request_ = nullptr;
    }
  }

 private:
  std::shared_ptr<bool> alive_;
  CefRefPtr<UrlClient> client_;
  CefRefPtr<CefURLRequest> cef_request_;
};

}  // namespace

std::unique_ptr<SuggestionRequest> FetchSuggestions(
    const std::string& url, std::function<void(const std::string& body)> done) {
  if (!AllowedSuggestUrl(url) || !done) {
    if (done) PostUI([done] { done(std::string()); });
    return nullptr;
  }
  return std::make_unique<RequestImpl>(url, std::move(done));
}

}  // namespace birch::engine
