#include "core/zoom_store.h"

#include <algorithm>
#include <cmath>

#include "core/codec.h"
#include "core/json.h"
#include "core/clear_data.h"

namespace birch::core {

ZoomStore::ZoomStore(std::string path) : path_(std::move(path)) {}

void ZoomStore::Load() {
  levels_.clear();
  std::string text;
  if (path_.empty() || !FileExists(path_) || !ReadFileUtf8Path(path_, &text)) return;
  std::map<std::string, double> decoded;
  if (Decode(text, &decoded)) levels_ = std::move(decoded);
}

double ZoomStore::Clamp(double factor) {
  if (!std::isfinite(factor)) return 1;
  return std::clamp(factor, 0.3, 3.0);
}

bool ZoomStore::Same(double a, double b) { return std::fabs(a - b) < 0.01; }

double ZoomStore::CefLevel(double factor) { return std::log(Clamp(factor)) / std::log(1.2); }

double ZoomStore::FromCefLevel(double level) {
  return std::isfinite(level) ? std::pow(1.2, level) : 1;
}

bool ZoomStore::ValidHost(const std::string& host) {
  if (host.empty() || host.size() > 253) return false;
  for (char c : host) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
                    c == '_' || c == ':' || c == '[' || c == ']';
    if (!ok) return false;
  }
  return true;
}

double ZoomStore::Level(const std::string& host, double default_zoom) const {
  auto found = levels_.find(host);
  return found == levels_.end() ? Clamp(default_zoom) : found->second;
}

bool ZoomStore::Set(const std::string& host, double level, double default_zoom) {
  if (!ValidHost(host)) return false;
  const double clamped = Clamp(level);
  const bool had = levels_.count(host) > 0;
  if (Same(clamped, Clamp(default_zoom))) {
    if (!had) return true;
    levels_.erase(host);
  } else {
    auto found = levels_.find(host);
    if (found != levels_.end() && found->second == clamped) return true;
    levels_[host] = clamped;
  }
  Save();
  return true;
}

void ZoomStore::ResetAll() {
  if (levels_.empty()) return;
  levels_.clear();
  Save();
}

size_t ZoomStore::Forget(const std::string& site_key) {
  if (site_key.empty()) return 0;
  size_t removed = 0;
  for (auto it = levels_.begin(); it != levels_.end();) {
    if (SiteKeyOf(it->first) == site_key) {
      it = levels_.erase(it);
      ++removed;
    } else {
      ++it;
    }
  }
  if (removed) Save();
  return removed;
}

std::string ZoomStore::Encode() const {
  Json out = Json::object();
  for (const auto& [host, level] : levels_) out[host] = level;
  return out.dump(2) + "\n";
}

bool ZoomStore::Decode(const std::string& text, std::map<std::string, double>* out) {
  Json j;
  if (!ParseJson(text, &j) || !j.is_object()) return false;
  std::map<std::string, double> levels;
  for (auto it = j.begin(); it != j.end(); ++it) {
    if (!ValidHost(it.key()) || !it.value().is_number()) return false;
    const double v = it.value().get<double>();
    if (!std::isfinite(v) || v < 0.3 - 1e-9 || v > 3 + 1e-9) return false;
    levels[it.key()] = v;
  }
  *out = std::move(levels);
  return true;
}

void ZoomStore::Save() const {
  if (path_.empty()) return;
  WriteFileAtomic(path_, Encode());
}

}  // namespace birch::core
