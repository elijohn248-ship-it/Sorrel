#include "core/file_name.h"

#include <algorithm>
#include <cstdint>

#include "core/codec.h"

namespace birch::core {

namespace {

constexpr size_t kMaxTypeBytes = 16;  // of one part, without its dot

bool AsciiAlnum(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// Windows drops trailing dots and spaces, so no name may end in one.
void TrimEnd(std::string* s) {
  while (!s->empty() && (s->back() == '.' || s->back() == ' ')) {
    s->pop_back();
  }
}

// The first |max_bytes| of |s|, less a character that would be cut in two.
std::string CutBytes(const std::string& s, size_t max_bytes) {
  if (s.size() <= max_bytes) return s;
  size_t end = max_bytes;
  while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80) --end;
  return s.substr(0, end);
}

}  // namespace

std::string FileNameType(const std::string& name) {
  const size_t dot = name.rfind('.');
  if (dot == std::string::npos || dot == 0) return std::string();
  const size_t length = name.size() - dot - 1;
  if (length == 0 || length > kMaxTypeBytes) return std::string();
  for (size_t i = dot + 1; i < name.size(); ++i) {
    if (!AsciiAlnum(static_cast<unsigned char>(name[i]))) return std::string();
  }
  // A compressed tar's type is both parts.
  constexpr size_t kTar = 4;  // ".tar"
  if (dot > kTar && ToLowerAscii(name.substr(dot - kTar, kTar)) == ".tar") {
    return name.substr(dot - kTar);
  }
  return name.substr(dot);
}

std::string ShortenFileName(const std::string& name, size_t max_bytes) {
  if (name.size() <= max_bytes) return name;
  std::string type = FileNameType(name);
  if (type.size() >= max_bytes) type.clear();
  std::string stem = CutBytes(name.substr(0, name.size() - type.size()),
                              max_bytes - type.size());
  TrimEnd(&stem);
  return stem + type;
}

std::string SafeFileName(const std::string& suggested) {
  std::string out;
  for (size_t i = 0; i < suggested.size();) {
    const unsigned char c = static_cast<unsigned char>(suggested[i]);
    if (c < 0x80) {
      const bool ok = AsciiAlnum(c) || c == '.' || c == '-' || c == '_' ||
                      c == ' ' || c == '(' || c == ')';
      out += ok ? static_cast<char>(c) : '_';
      ++i;
      continue;
    }
    // Decode the UTF-8 sequence to drop C1 controls (U+0080-U+009F) and the
    // Unicode BiDi overrides and isolates, which can disguise a file's type.
    uint32_t cp = 0;
    size_t len = 1;
    if ((c & 0xE0) == 0xC0 && i + 1 < suggested.size()) {
      cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(suggested[i + 1]) & 0x3F);
      len = 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < suggested.size()) {
      cp = ((c & 0x0F) << 12) |
           ((static_cast<unsigned char>(suggested[i + 1]) & 0x3F) << 6) |
           (static_cast<unsigned char>(suggested[i + 2]) & 0x3F);
      len = 3;
    } else if ((c & 0xF8) == 0xF0 && i + 3 < suggested.size()) {
      cp = ((c & 0x07) << 18) |
           ((static_cast<unsigned char>(suggested[i + 1]) & 0x3F) << 12) |
           ((static_cast<unsigned char>(suggested[i + 2]) & 0x3F) << 6) |
           (static_cast<unsigned char>(suggested[i + 3]) & 0x3F);
      len = 4;
    }
    const bool is_ctrl = cp >= 0x80 && cp <= 0x9F;
    const bool is_bidi = (cp >= 0x202A && cp <= 0x202E) ||
                         (cp >= 0x2066 && cp <= 0x2069) ||
                         cp == 0x200E || cp == 0x200F || cp == 0x061C;
    if (!is_ctrl && !is_bidi) out.append(suggested, i, len);
    i += len;
  }
  TrimEnd(&out);
  if (out.empty() || out[0] == '.') {
    out = "download" + out;
  }
  // Reserved Windows device names (CON, NUL, COM1, …) get a prefix.
  const std::string stem = ToLowerAscii(out.substr(0, out.find('.')));
  for (const char* dev : {"con", "prn", "aux", "nul", "com1", "com2", "com3",
                          "com4", "com5", "com6", "com7", "com8", "com9",
                          "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6",
                          "lpt7", "lpt8", "lpt9"}) {
    if (stem == dev) {
      out = "_" + out;
      break;
    }
  }
  out = ShortenFileName(out, kMaxFileNameBytes);
  // Shortening a name of spaces can leave its type alone, a hidden file.
  return out[0] == '.' ? "download" + out : out;
}

size_t WindowsFileNameRoom(size_t folder_bytes) {
  constexpr size_t kPath = 259, kExtra = 1 + 7 + 16, kLeast = 32;
  if (folder_bytes + kExtra + kLeast >= kPath) return kLeast;
  return std::min(kMaxFileNameBytes, kPath - kExtra - folder_bytes);
}

}  // namespace birch::core
