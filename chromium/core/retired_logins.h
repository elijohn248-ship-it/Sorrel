// The separate cookies and site data ("Chromium/Space-<uuid>" in the profile)
// of Spaces that were deleted or went back to the shared logins; the Mac's
// RetiredLogins (Cleanup.swift). Chromium holds a storage folder open until it
// quits, so its id is written down and the folder goes at the next launch,
// before any Space opens its storage.
#ifndef BIRCH_CORE_RETIRED_LOGINS_H_
#define BIRCH_CORE_RETIRED_LOGINS_H_

#include <cstddef>
#include <set>
#include <string>

namespace birch::core {

// Adds |profile_id| to <profile_dir>/retired-logins.txt (one UUID per line).
bool RetireLogins(const std::string& profile_dir, const std::string& profile_id);

// Deletes the storage of every retired id that is not |in_use|, and returns
// how many folders went. An id in use is dropped from the list (its Space's
// removal was never saved); one whose folder can't be deleted stays for later.
size_t DeleteRetiredLogins(const std::string& profile_dir,
                           const std::set<std::string>& in_use);

}  // namespace birch::core

#endif  // BIRCH_CORE_RETIRED_LOGINS_H_
