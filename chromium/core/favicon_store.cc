#include "core/favicon_store.h"

#include <utility>

#include "core/clear_data.h"
#include "core/codec.h"
#include "core/json.h"

namespace birch::core {

namespace {
// PNG signature: only real PNGs (re-encoded by Chromium) are kept.
bool LooksLikePng(const std::string& data) {
  static const char kSig[] = "\x89PNG\r\n\x1a\n";
  return data.size() > 8 && data.compare(0, 8, kSig, 8) == 0;
}
std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  return s;
}
}  // namespace

FaviconStore::FaviconStore(std::string dir) : dir_(std::move(dir)) {}

bool FaviconStore::ValidHost(const std::string& host) {
  if (host.empty() || host.size() > 253 || host.front() == '.' || host.find("..") != std::string::npos) {
    return false;
  }
  for (char c : host) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
  }
  return true;
}

std::string FaviconStore::FileFor(const std::string& host) const {
  return JoinPath(dir_, host + ".png");
}

void FaviconStore::LoadIndex() {
  if (index_loaded_) return;
  index_loaded_ = true;
  if (dir_.empty()) return;
  std::string text;
  Json index;
  if (!ReadFileUtf8Path(JoinPath(dir_, "index.json"), &text) || !ParseJson(text, &index) ||
      !index.is_object()) {
    return;
  }
  for (auto it = index.begin(); it != index.end(); ++it) {
    if (ValidHost(it.key()) && it.value().is_number_integer()) fetched_[it.key()] = it.value().get<int64_t>();
  }
}

void FaviconStore::SaveIndex() const {
  if (dir_.empty()) return;
  Json index = Json::object();
  for (const auto& [host, when] : fetched_) index[host] = when;
  MakeDirectories(dir_);
  WriteFileAtomic(JoinPath(dir_, "index.json"), index.dump());
}

void FaviconStore::Put(const std::string& host_in, const std::string& png, int64_t now_seconds) {
  const std::string host = Lower(host_in);
  if (!ValidHost(host) || png.size() > kMaxBytes || !LooksLikePng(png)) return;
  LoadIndex();
  auto known = memory_.find(host);
  if (known != memory_.end() && known->second == png) return;
  memory_[host] = png;
  missing_.erase(host);
  fetched_[host] = now_seconds;
  if (!dir_.empty() && MakeDirectories(dir_)) {
    WriteFileAtomic(FileFor(host), png);
    SaveIndex();
  }
  ++generation_;
}

std::optional<std::string> FaviconStore::Get(const std::string& host_in) {
  const std::string host = Lower(host_in);
  if (!ValidHost(host)) return std::nullopt;
  auto it = memory_.find(host);
  if (it != memory_.end()) return it->second;
  if (missing_.count(host) || dir_.empty()) return std::nullopt;
  LoadIndex();
  std::string png;
  if (fetched_.count(host) && ReadFileUtf8Path(FileFor(host), &png) && png.size() <= kMaxBytes &&
      LooksLikePng(png)) {
    memory_[host] = png;
    return png;
  }
  missing_.insert(host);
  return std::nullopt;
}

size_t FaviconStore::Forget(int64_t since, const std::string& site_key) {
  LoadIndex();
  size_t removed = 0;
  for (auto it = fetched_.begin(); it != fetched_.end();) {
    const bool in_range = since == 0 || it->second >= since;
    const bool on_site = site_key.empty() || SiteKeyOf(it->first) == site_key;
    if (in_range && on_site) {
      if (!dir_.empty()) RemoveFileUtf8Path(FileFor(it->first));
      memory_.erase(it->first);
      it = fetched_.erase(it);
      ++removed;
    } else {
      ++it;
    }
  }
  missing_.clear();
  if (removed) {
    SaveIndex();
    ++generation_;
  }
  return removed;
}

}  // namespace birch::core
