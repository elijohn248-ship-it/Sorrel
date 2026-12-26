// Windows: known folders, environment, Mark of the Web.
#include <windows.h>
#include <aclapi.h>
#include <knownfolders.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <cctype>
#include <ctime>
#include <cwchar>
#include <string>
#include <vector>

#include "core/codec.h"
#include "platform/platform.h"

namespace birch::platform {

namespace {

std::wstring Wide(const std::string& s) {
  if (s.empty()) {
    return std::wstring();
  }
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                              nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0],
                      n);
  return w;
}

std::string Narrow(const wchar_t* w, size_t len) {
  if (len == 0) {
    return std::string();
  }
  int n = WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(len), nullptr, 0,
                              nullptr, nullptr);
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(len), &out[0], n,
                      nullptr, nullptr);
  return out;
}

std::string KnownFolder(REFKNOWNFOLDERID id) {
  PWSTR path = nullptr;
  std::string out;
  if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &path)) &&
      path) {
    out = Narrow(path, wcslen(path));
  }
  CoTaskMemFree(path);
  return out;
}

}  // namespace

void StripTestEnv() {
#ifndef BIRCH_TEST_HOOKS
  LPWCH block = GetEnvironmentStringsW();
  if (!block) return;
  std::vector<std::wstring> drop;
  for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
    if (wcsncmp(p, L"BIRCH_", 6) == 0) {
      const wchar_t* eq = wcschr(p, L'=');
      drop.emplace_back(p, eq ? static_cast<size_t>(eq - p) : wcslen(p));
    }
  }
  FreeEnvironmentStringsW(block);
  for (const std::wstring& name : drop) {
    SetEnvironmentVariableW(name.c_str(), nullptr);
  }
#endif
}

std::string Env(const char* name) {
#ifndef BIRCH_TEST_HOOKS
  if (name && core::StartsWith(name, "BIRCH_")) {
    return std::string();
  }
#endif
  std::wstring wname = Wide(name);
  DWORD n = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
  if (n == 0) {
    return std::string();
  }
  std::wstring buffer(n, L'\0');
  DWORD got = GetEnvironmentVariableW(wname.c_str(), &buffer[0], n);
  return got == 0 || got >= n ? std::string() : Narrow(buffer.c_str(), got);
}

std::string DefaultProfileDir() {
  std::string base = KnownFolder(FOLDERID_LocalAppData);
  if (base.empty()) {
    base = Env("LOCALAPPDATA");
  }
  return core::JoinPath(base, "Birch");
}

std::string DefaultDownloadsDir() {
  std::string dir = KnownFolder(FOLDERID_Downloads);
  if (dir.empty()) {
    dir = core::JoinPath(Env("USERPROFILE"), "Downloads");
  }
  return dir;
}

std::string ExecutableDir() {
  std::wstring buffer(MAX_PATH, L'\0');
  while (true) {
    DWORD n = GetModuleFileNameW(nullptr, &buffer[0],
                                 static_cast<DWORD>(buffer.size()));
    if (n == 0) {
      return std::string();
    }
    if (n < buffer.size()) {
      buffer.resize(n);
      break;
    }
    buffer.resize(buffer.size() * 2);
  }
  size_t slash = buffer.find_last_of(L"\\/");
  std::wstring dir = slash == std::wstring::npos ? buffer : buffer.substr(0, slash);
  return Narrow(dir.c_str(), dir.size());
}

std::string PrepareAppFolderForSandbox() {
  std::wstring dir = Wide(ExecutableDir());
  PSID sid = nullptr;
  if (dir.empty() || !ConvertStringSidToSidW(L"S-1-15-2-2", &sid)) {
    return "failed";
  }
  std::string result = "failed";
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (GetNamedSecurityInfoW(dir.c_str(), SE_FILE_OBJECT,
                            DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl,
                            nullptr, &sd) == ERROR_SUCCESS) {
    TRUSTEE_W trustee = {};
    trustee.TrusteeForm = TRUSTEE_IS_SID;
    trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
    trustee.ptstrName = static_cast<LPWSTR>(sid);
    ACCESS_MASK rights = 0;
    const ACCESS_MASK kWanted = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
    if (dacl && GetEffectiveRightsFromAclW(dacl, &trustee, &rights) ==
                    ERROR_SUCCESS &&
        (rights & kWanted) == kWanted) {
      result = "present";
    } else {
      EXPLICIT_ACCESS_W ea = {};
      ea.grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
      ea.grfAccessMode = GRANT_ACCESS;
      ea.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
      ea.Trustee = trustee;
      PACL updated = nullptr;
      if (SetEntriesInAclW(1, &ea, dacl, &updated) == ERROR_SUCCESS) {
        if (SetNamedSecurityInfoW(&dir[0], SE_FILE_OBJECT,
                                  DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                  updated, nullptr) == ERROR_SUCCESS) {
          result = "added";
        }
        LocalFree(updated);
      }
    }
    LocalFree(sd);
  }
  LocalFree(sid);
  return result;
}

std::string ReadDownloadMark(const std::string& path) {
  std::string data;
  if (!core::ReadFileUtf8Path(path + ":Zone.Identifier", &data)) {
    return std::string();
  }
  return data;
}

bool StripDownloadOrigin(const std::string& path) {
  // ZoneId=3 is the Internet zone, as Chromium writes for web downloads;
  // HostUrl and ReferrerUrl are left out.
  static const char kMark[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
  HANDLE h = CreateFileW(Wide(path + ":Zone.Identifier").c_str(),
                         GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return false;
  }
  DWORD written = 0;
  BOOL ok = WriteFile(h, kMark, static_cast<DWORD>(sizeof(kMark) - 1),
                      &written, nullptr);
  CloseHandle(h);
  return ok && written == sizeof(kMark) - 1;
}

bool OpenWithDefaultApp(const std::string& path) {
  if (path.size() < 3) return false;
  HINSTANCE r = ShellExecuteW(nullptr, L"open", Wide(path).c_str(), nullptr,
                              nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<INT_PTR>(r) > 32;
}

bool ShowInFileManager(const std::string& path) {
  if (path.size() < 3) return false;
  std::wstring args = L"/select,\"" + Wide(path) + L"\"";
  HINSTANCE r = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(),
                              nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<INT_PTR>(r) > 32;
}

namespace {
// The App Paths registration of |exe| ("firefox.exe"): its default value.
std::wstring AppPath(const std::wstring& exe) {
  const std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + exe;
  for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
    wchar_t buffer[MAX_PATH * 2];
    DWORD size = sizeof(buffer) - sizeof(wchar_t);
    DWORD type = 0;
    if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, &type,
                     buffer, &size) != ERROR_SUCCESS) {
      continue;
    }
    std::wstring path(buffer);
    if (path.size() >= 2 && path.front() == L'"' && path.back() == L'"') path = path.substr(1, path.size() - 2);
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) return path;
  }
  return std::wstring();
}
}  // namespace

BrowserLaunch OpenInBrowser(const std::string& name, const std::string& url) {
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) return BrowserLaunch::kFailed;
  if (name.empty() || name.find_first_of("/\\:") != std::string::npos) return BrowserLaunch::kNotInstalled;
  std::string lower = name;
  for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  std::wstring exe;
  for (const std::string& candidate : {name, lower, lower.substr(0, lower.find(' '))}) {
    exe = AppPath(Wide(candidate) + L".exe");
    if (!exe.empty()) break;
  }
  if (exe.empty()) return BrowserLaunch::kNotInstalled;
  if (IsTestRun()) {
    const std::wstring home = Wide(ProfileDir());
    if (exe.size() <= home.size() || _wcsnicmp(exe.c_str(), home.c_str(), home.size()) != 0) {
      Log("fallback browser: refused to start a program outside the test profile");
      return BrowserLaunch::kFailed;
    }
  }
  // CreateProcess with the program named apart from the command line: the
  // URL is one quoted argument and no shell reads it (http/https has no quotes).
  if (url.find('"') != std::string::npos) return BrowserLaunch::kFailed;
  std::wstring command = L"\"" + exe + L"\" \"" + Wide(url) + L"\"";
  STARTUPINFOW startup = {sizeof(startup)};
  PROCESS_INFORMATION info = {};
  if (!CreateProcessW(exe.c_str(), &command[0], nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr,
                      &startup, &info)) {
    return BrowserLaunch::kFailed;
  }
  CloseHandle(info.hThread);
  CloseHandle(info.hProcess);
  return BrowserLaunch::kLaunched;
}

void SetWindowCornerRadius(unsigned long, int) {}  // Windows rounds its own windows

int64_t LocalUtcOffsetSeconds() {
  TIME_ZONE_INFORMATION tz;
  DWORD kind = GetTimeZoneInformation(&tz);
  LONG bias = tz.Bias + (kind == TIME_ZONE_ID_DAYLIGHT ? tz.DaylightBias : tz.StandardBias);
  return -static_cast<int64_t>(bias) * 60;
}

namespace {

std::wstring ExePathW() {
  std::wstring buffer(MAX_PATH, L'\0');
  while (true) {
    DWORD n = GetModuleFileNameW(nullptr, &buffer[0],
                                 static_cast<DWORD>(buffer.size()));
    if (n == 0) return {};
    if (n < buffer.size()) {
      buffer.resize(n);
      return buffer;
    }
    buffer.resize(buffer.size() * 2);
  }
}

bool RegSetStr(HKEY root, const wchar_t* subkey, const wchar_t* name,
               const std::wstring& value) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE,
                      KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
  LONG rc = RegSetValueExW(key, name, 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(value.c_str()), bytes);
  RegCloseKey(key);
  return rc == ERROR_SUCCESS;
}

std::string RegReadStr(HKEY root, const wchar_t* subkey, const wchar_t* name) {
  DWORD size = 0;
  if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) !=
          ERROR_SUCCESS ||
      size < sizeof(wchar_t)) {
    return {};
  }
  std::wstring buf(size / sizeof(wchar_t), L'\0');
  if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ, nullptr, &buf[0], &size) !=
      ERROR_SUCCESS) {
    return {};
  }
  while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
  return Narrow(buf.c_str(), buf.size());
}

}  // namespace

void RegisterUrlHandler() {
  if (IsTestRun()) return;
  const std::wstring exe = ExePathW();
  if (exe.empty()) return;
  const std::wstring cmd = L"\"" + exe + L"\" -- \"%1\"";
  const std::wstring icon = exe + L",0";
  RegSetStr(HKEY_CURRENT_USER, L"Software\\Clients\\StartMenuInternet\\Birch",
            nullptr, L"Aureo");
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\shell\\open\\command",
            nullptr, cmd);
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities",
            L"ApplicationName", L"Aureo");
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities",
            L"ApplicationDescription", L"Aureo web browser");
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities",
            L"ApplicationIcon", icon);
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities\\URLAssociations",
            L"http", L"BirchHTML");
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities\\URLAssociations",
            L"https", L"BirchHTML");
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities\\FileAssociations",
            L".htm", L"BirchHTML");
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities\\FileAssociations",
            L".html", L"BirchHTML");
  RegSetStr(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", L"Birch",
            L"Software\\Clients\\StartMenuInternet\\Birch\\Capabilities");
  RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\BirchHTML", nullptr,
            L"Aureo HTML Document");
  RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\BirchHTML",
            L"FriendlyTypeName", L"Aureo");
  RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\BirchHTML\\DefaultIcon",
            nullptr, icon);
  RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\BirchHTML\\Application",
            L"ApplicationName", L"Aureo");
  RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\BirchHTML\\Application",
            L"ApplicationIcon", icon);
  RegSetStr(HKEY_CURRENT_USER,
            L"Software\\Classes\\BirchHTML\\shell\\open\\command", nullptr, cmd);
}

DefaultBrowserInfo GetDefaultBrowser() {
  if (IsTestRun()) {
    std::string override_val = Env("BIRCH_DEFAULT_BROWSER");
    if (!override_val.empty()) {
      if (override_val == "unsupported") return {false, false, {}};
      if (override_val == "birch") return {true, true, "Aureo"};
      return {true, false, override_val};
    }
  }
  const std::string prog_id = RegReadStr(
      HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\https\\UserChoice",
      L"ProgId");
  if (prog_id == "BirchHTML") {
    return {true, true, "Aureo"};
  }
  std::string name;
  if (!prog_id.empty()) {
    const std::wstring wprog = Wide(prog_id);
    name = RegReadStr(HKEY_CLASSES_ROOT, (wprog + L"\\Application").c_str(),
                      L"ApplicationName");
    if (name.empty()) {
      name = RegReadStr(HKEY_CLASSES_ROOT, wprog.c_str(), L"FriendlyTypeName");
    }
    if (name.empty()) {
      if (prog_id == "MSEdgeHTM") name = "Microsoft Edge";
      else if (prog_id == "ChromeHTML") name = "Google Chrome";
      else if (core::StartsWith(prog_id, "FirefoxURL")) name = "Firefox";
    }
  }
  return {true, false, name};
}

std::string SetDefaultBrowser() {
  if (IsTestRun()) {
    Log("settings: default browser action (test)");
    if (Env("BIRCH_DEFAULT_BROWSER") == "unsupported") {
      return "Default browser settings are not available here.";
    }
    return {};
  }
  RegisterUrlHandler();
  HINSTANCE r = ShellExecuteW(
      nullptr, L"open", L"ms-settings:defaultapps?registeredAppUser=Birch",
      nullptr, nullptr, SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(r) <= 32) {
    r = ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr,
                      nullptr, SW_SHOWNORMAL);
  }
  return reinterpret_cast<INT_PTR>(r) > 32
             ? std::string()
             : std::string("Could not open Windows Settings.");
}

}  // namespace birch::platform
