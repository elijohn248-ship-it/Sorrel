// Per-site page zoom, as the Mac's ZoomStore (Data.swift) keeps it: a site you
// zoom keeps its own level; every other site uses Settings ▸ Websites ▸
// Default page zoom (settings.json `defaultPageZoom`). Saved as zoom.json
// (spec/saved-data.md: `{host: level}`, a level equal to the default left out;
// an edition-specific file). Private windows use a store with no file, so
// nothing they zoom is ever written.
//
// Levels are factors (1 = 100 %). Chromium's own zoom levels are logarithmic
// (factor = 1.2^level); CefLevel/FromCefLevel convert. Engine-free.
#ifndef BIRCH_CORE_ZOOM_STORE_H_
#define BIRCH_CORE_ZOOM_STORE_H_

#include <cstddef>
#include <map>
#include <string>

namespace birch::core {

class ZoomStore {
 public:
  // |path|: the zoom.json to read and write ("" = memory only).
  explicit ZoomStore(std::string path = std::string());

  // Reads |path| (a missing or unreadable file starts empty; an unreadable
  // one is left as it is until the next change replaces it).
  void Load();

  // The site's own level, or |default_zoom|.
  double Level(const std::string& host, double default_zoom) const;
  bool HasOwn(const std::string& host) const { return levels_.count(host) > 0; }
  // Remembers |level| for |host| (clamped); a level equal to the default is
  // forgotten instead. Returns false for a host that cannot be a key.
  bool Set(const std::string& host, double level, double default_zoom);
  // Sites that keep a zoom of their own (Settings ▸ Websites).
  size_t site_count() const { return levels_.size(); }
  // Reset All: every site back to the default.
  void ResetAll();
  // Forget This Site: every host on |site_key| (core::SiteKeyOf); how many.
  size_t Forget(const std::string& site_key);
  const std::map<std::string, double>& levels() const { return levels_; }

  // The Mac's steps: x1.1 in, /1.1 out, between 30 % and 300 %.
  static double Clamp(double factor);
  static double ZoomIn(double factor) { return Clamp(factor * 1.1); }
  static double ZoomOut(double factor) { return Clamp(factor / 1.1); }
  static bool Same(double a, double b);  // within 0.01 (the Mac's rule)
  static double CefLevel(double factor);
  static double FromCefLevel(double level);
  // A host as Chromium canonicalises it: lowercase letters, digits, . - _ :
  // [ ] (IPv6), at most 253 bytes.
  static bool ValidHost(const std::string& host);

  // zoom.json text (sorted keys) and its strict reading (an object of
  // host -> number in range; anything else fails the whole file).
  std::string Encode() const;
  static bool Decode(const std::string& text, std::map<std::string, double>* out);

 private:
  void Save() const;

  std::string path_;
  std::map<std::string, double> levels_;
};

}  // namespace birch::core

#endif  // BIRCH_CORE_ZOOM_STORE_H_
