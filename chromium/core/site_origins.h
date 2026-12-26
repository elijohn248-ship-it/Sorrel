// Which web origins may have stored something on this computer
// (site-origins.json): Chromium clears site storage (localStorage, IndexedDB,
// service workers) one named origin at a time, and cannot list them, so Aureo
// must know the names in a later run too (engine/clear_data.h). Only scheme,
// host and port, per storage context, never a page's address, a time or
// anything of a private window. An origin leaves the list when its storage is
// cleared, a separate-login space's whole list when its logins go.
#ifndef BIRCH_CORE_SITE_ORIGINS_H_
#define BIRCH_CORE_SITE_ORIGINS_H_

#include <map>
#include <set>
#include <string>

namespace birch::core {

class SiteOrigins {
 public:
  // The normal profile's name; a separate-login space's is its profile UUID.
  static constexpr const char* kNormal = "normal";

  SiteOrigins() = default;  // memory only
  explicit SiteOrigins(std::string path);
  void Load();

  // Lowercase http(s)://host[:port] only; anything else is ignored.
  static bool ValidOrigin(const std::string& origin);
  void Add(const std::string& context, const std::string& origin);
  void Remove(const std::string& context, const std::set<std::string>& origins);
  void RemoveContext(const std::string& context);
  std::set<std::string> Of(const std::string& context) const;

  std::string Encode() const;
  static bool Decode(const std::string& text, std::map<std::string, std::set<std::string>>* out);

 private:
  void Save() const;
  std::string path_;
  std::map<std::string, std::set<std::string>> origins_;
};

}  // namespace birch::core

#endif  // BIRCH_CORE_SITE_ORIGINS_H_
