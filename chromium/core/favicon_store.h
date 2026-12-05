// Site icons, as the Mac's FaviconStore keeps them: one PNG per host in the
// profile's "favicons" folder, plus an index of when each was fetched, and a
// small cache in memory. Private windows never fetch or show icons, so they
// never reach this store. Clear Browsing Data with the cache removes icons
// fetched in its range; Forget This Site removes that site's; Free Up Memory
// empties the memory cache (the files stay).
#ifndef BIRCH_CORE_FAVICON_STORE_H_
#define BIRCH_CORE_FAVICON_STORE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace birch::core {

class FaviconStore {
 public:
  // |dir| is the folder for the files ("" keeps icons in memory only).
  explicit FaviconStore(std::string dir);

  // A host's icon as PNG bytes. Hosts are lowercased; anything but
  // [a-z0-9.-] (and more than 253 characters) is refused.
  void Put(const std::string& host, const std::string& png, int64_t now_seconds);
  std::optional<std::string> Get(const std::string& host);
  // Removes icons fetched at or after |since| (0 = all) whose host is on
  // |site_key| ("" = every site); returns how many.
  size_t Forget(int64_t since, const std::string& site_key);
  void TrimMemory() { memory_.clear(); missing_.clear(); }
  // Changes whenever an icon is added or removed.
  uint64_t generation() const { return generation_; }

  static bool ValidHost(const std::string& host);
  static constexpr size_t kMaxBytes = 64 * 1024;

 private:
  void LoadIndex();
  void SaveIndex() const;
  std::string FileFor(const std::string& host) const;

  std::string dir_;
  bool index_loaded_ = false;
  std::map<std::string, int64_t> fetched_;  // host -> unix seconds
  std::map<std::string, std::string> memory_;
  std::set<std::string> missing_;
  uint64_t generation_ = 0;
};

}  // namespace birch::core

#endif  // BIRCH_CORE_FAVICON_STORE_H_
