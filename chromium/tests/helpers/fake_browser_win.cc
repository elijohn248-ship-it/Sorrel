// The backup browser of the commandbar checks on Windows, where a script
// cannot stand in for one. The hook copies it to <profile>/fakebin; it writes
// the address it was given to <profile>/fallback.out. Never packaged.
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>

int wmain(int argc, wchar_t** argv) {
  if (argc != 2) return 2;
  std::wstring self(32768, L'\0');
  const DWORD n = GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
  if (n == 0 || n >= self.size()) return 3;
  self.resize(n);
  const std::u8string url = std::filesystem::path(argv[1]).u8string();
  std::ofstream out(std::filesystem::path(self).parent_path().parent_path() / "fallback.out", std::ios::binary);
  out.write(reinterpret_cast<const char*>(url.data()), static_cast<std::streamsize>(url.size()));
  out.close();
  return out ? 0 : 4;
}
