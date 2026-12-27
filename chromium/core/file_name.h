// The name a download is saved under: safe on every system, and cut from the
// middle rather than the end when it is too long, so it keeps its type
// (".pdf", ".tar.gz"). Pure; engine/cef/downloads.cc picks the folder and a
// free name. Checked by birch_commandbar_tests.
#ifndef BIRCH_CORE_FILE_NAME_H_
#define BIRCH_CORE_FILE_NAME_H_

#include <cstddef>
#include <string>

namespace birch::core {

// Longest saved name in bytes: under every file system's 255 with room for
// " (1)" and Chromium's ".crdownload" while it runs.
inline constexpr size_t kMaxFileNameBytes = 200;

// The part of |name| that says what the file is: ".pdf", or both parts of
// ".tar.gz". "" when it has none (no dot, a leading or trailing dot only, or
// a last part too long or too odd to be a type).
std::string FileNameType(const std::string& name);

// |name| in at most |max_bytes|, never cut inside a UTF-8 character. The
// type stays; what comes before it gives way.
std::string ShortenFileName(const std::string& name, size_t max_bytes);

// Keeps letters (any script), digits and . - _ ( ) space; anything that could
// form a path, a device name or a hidden file is replaced, and characters that
// reverse or hide text (BiDi, C1 controls) are dropped. At most
// kMaxFileNameBytes long.
std::string SafeFileName(const std::string& suggested);

// Longest name, in bytes, that still opens in a folder whose path is
// |folder_bytes| long on Windows, where a whole path holds 259 characters:
// less the separator, a " (9999)" and ":Zone.Identifier" (longer than
// ".crdownload"). At most kMaxFileNameBytes; a folder too deep for any useful
// name gets a short one, and the download fails as it would for any name.
size_t WindowsFileNameRoom(size_t folder_bytes);

}  // namespace birch::core

#endif  // BIRCH_CORE_FILE_NAME_H_
