#include "core/site_origins.h"

#include <utility>

#include "core/codec.h"
#include "core/json.h"

namespace birch::core {

SiteOrigins::SiteOrigins(std::string path) : path_(std::move(path)) {}

void SiteOrigins::Load() {
  origins_.clear();
  std::string text;
  if (path_.empty() || !FileExists(path_) || !ReadFileUtf8Path(path_, &text)) return;
  std::map<std::string, std::set<std::string>> decoded;
  if (Decode(text, &decoded)) origins_ = std::move(decoded);
}

bool SiteOrigins::ValidOrigin(const std::string& origin) {
  size_t start = 0;
  if (origin.rfind("https://", 0) == 0) start = 8;
  else if (origin.rfind("http://", 0) == 0) start = 7;
  if (start == 0 || origin.size() == start || origin.size() > 300) return false;
  for (size_t i = start; i < origin.size(); ++i) {
    const char c = origin[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
                    c == '_' || c == ':' || c == '[' || c == ']';
    if (!ok) return false;
  }
  return true;
}

void SiteOrigins::Add(const std::string& context, const std::string& origin) {
  if (context.empty() || !ValidOrigin(origin)) return;
  if (origins_[context].insert(origin).second) Save();
}

void SiteOrigins::Remove(const std::string& context, const std::set<std::string>& origins) {
  auto found = origins_.find(context);
  if (found == origins_.end()) return;
  size_t removed = 0;
  for (const std::string& origin : origins) removed += found->second.erase(origin);
  if (found->second.empty()) origins_.erase(found);
  if (removed) Save();
}

void SiteOrigins::RemoveContext(const std::string& context) {
  if (origins_.erase(context)) Save();
}

std::set<std::string> SiteOrigins::Of(const std::string& context) const {
  auto found = origins_.find(context);
  return found == origins_.end() ? std::set<std::string>() : found->second;
}

std::string SiteOrigins::Encode() const {
  Json out = Json::object();
  for (const auto& [context, origins] : origins_) out[context] = origins;
  return out.dump(2) + "\n";
}

bool SiteOrigins::Decode(const std::string& text,
                         std::map<std::string, std::set<std::string>>* out) {
  Json j;
  if (!ParseJson(text, &j) || !j.is_object()) return false;
  std::map<std::string, std::set<std::string>> all;
  for (auto it = j.begin(); it != j.end(); ++it) {
    if (it.key().empty() || !it.value().is_array()) return false;
    for (const Json& origin : it.value()) {
      // One damaged line must not lose the others: their storage could then
      // never be cleared.
      if (origin.is_string() && ValidOrigin(origin.get<std::string>())) {
        all[it.key()].insert(origin.get<std::string>());
      }
    }
  }
  *out = std::move(all);
  return true;
}

void SiteOrigins::Save() const {
  if (!path_.empty()) WriteFileAtomic(path_, Encode());
}

}  // namespace birch::core
