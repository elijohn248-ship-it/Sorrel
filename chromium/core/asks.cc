#include "core/asks.h"

#include "core/json.h"

namespace birch::core::asks {

bool QuietWhenClicked(const std::string& scheme) {
  return scheme == "mailto" || scheme == "tel" || scheme == "sms" ||
         scheme == "facetime";
}

bool ValidScheme(const std::string& scheme) {
  if (scheme.empty() || scheme.size() > 32) {
    return false;
  }
  for (size_t i = 0; i < scheme.size(); ++i) {
    char c = scheme[i];
    bool letter = c >= 'a' && c <= 'z';
    bool other = (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
    if (!(letter || (i > 0 && other))) {
      return false;
    }
  }
  return true;
}

std::string Shorten(const std::string& text, size_t max_bytes) {
  std::string out;
  for (unsigned char c : text) {
    if ((c < 0x20 && c != '\n') || c == 0x7F) {
      continue;
    }
    if (out.size() >= max_bytes) {
      // Stopping inside a UTF-8 character: drop its first half too.
      if ((c & 0xC0) == 0x80) {
        while (!out.empty() &&
               (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) {
          out.pop_back();
        }
        if (!out.empty()) {
          out.pop_back();
        }
      }
      break;
    }
    out += static_cast<char>(c);
  }
  return out;
}

std::string MediaWhat(bool camera, bool microphone) {
  if (camera && microphone) return "camera and microphone";
  if (camera) return "camera";
  if (microphone) return "microphone";
  return std::string();
}

std::string MediaKey(const std::string& origin, const std::string& top,
                     const std::string& what) {
  return origin + "|" + top + "|" + what;
}

std::string RequestJson(const Request& r) {
  const char* kind = r.kind == Kind::kOpenApp     ? "app"
                     : r.kind == Kind::kDownload  ? "download"
                     : r.kind == Kind::kPermission ? "permission"
                     : r.kind == Kind::kSignIn     ? "signin"
                     : r.kind == Kind::kClose      ? "close"
                                                  : "dialog";
  Json j = {{"id", r.id},
            {"kind", kind},
            {"site", r.site},
            {"scheme", r.scheme},
            {"file", r.file_name},
            {"dialog", r.dialog},
            {"message", r.message},
            {"default", r.default_text},
            {"canSilence", r.can_silence},
            {"remembers", r.remembers},
            {"what", r.what},
            {"top", r.top},
            {"count", r.count}};
  return j.dump(-1, ' ', false, Json::error_handler_t::replace);
}

}  // namespace birch::core::asks
