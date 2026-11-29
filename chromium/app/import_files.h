// Files for Import from Another Browser: where the Chromium-family browsers
// keep their Bookmarks, and reading a file with a size cap. Read-only: nothing
// is copied or kept, and nothing is read until the person has picked the
// source in the card. (Parsing is core/import.h.)
//
//  * Chromium-family `Bookmarks` files are looked for only in the standard
//    folders of the current user (Linux: XDG config home; Windows: Local
//    AppData), and on Linux only files that user owns are read.
//  * Test runs (BIRCH_HOME set) may point BIRCH_IMPORT_ROOT at a folder with
//    <source id>/<profile>/Bookmarks (chromium/tests/fixtures/import/config).
//  * A file the person picks comes from a native file dialog (the card's own
//    browser); a path never arrives from a channel message or a page.
//
// Owner: wave-3 agent 8 (cx-peek-split-library).
#ifndef BIRCH_APP_IMPORT_FILES_H_
#define BIRCH_APP_IMPORT_FILES_H_

#include <string>
#include <vector>

namespace birch::app::import_files {

struct Profile {
  std::string name;  // the profile folder's name: "Default", "Profile 1"
  std::string path;  // its Bookmarks file
};

// The profiles of the Chromium-family source |source_id| that have a
// Bookmarks file (a file-exists check only: nothing is read). At most 32,
// "Default" first.
std::vector<Profile> FindProfiles(const std::string& source_id);

enum class ReadResult { kOk, kMissing, kTooLarge, kNotAFile, kNotYours, kError };
// Reads at most |max_bytes| of a regular file. |own_files_only|: refuse a file
// the current user does not own (Linux). A symlink is followed.
ReadResult ReadCapped(const std::string& path, size_t max_bytes, bool own_files_only,
                      std::string* data);
// A sentence for the card ("The file is too large (over 50 MB).").
std::string Describe(ReadResult result);

}  // namespace birch::app::import_files

#endif  // BIRCH_APP_IMPORT_FILES_H_
