#include "core/file_name.h"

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
  for (unsigned char c : suggested) {
    const bool ok = c >= 0x80 || AsciiAlnum(c) || c == '.' || c == '-' ||
                    c == '_' || c == ' ' || c == '(' || c == ')';
    out += ok ? static_cast<char>(c) : '_';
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

}  // namespace birch::core
