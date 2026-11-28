#include "engine/extensions/ubol_page.h"

#include <filesystem>
#include <system_error>

#include "core/codec.h"
#include "core/extension_id.h"
#include "core/json.h"
#include "engine/extensions/bundled.h"

namespace birch::engine::extensions {

namespace {

struct Info {
  std::string id, url;
};

const Info& Get() {
  static const Info info = [] {
    Info out;
    std::string dir = BundledBlockerDir();
    if (dir.empty()) return out;
    std::error_code ec;
    std::filesystem::path real = std::filesystem::canonical(
        std::filesystem::path(std::u8string(
            reinterpret_cast<const char8_t*>(dir.data()), dir.size())),
        ec);
    if (ec) return out;
#ifdef _WIN32
    const std::wstring& native = real.native();
    std::string bytes(reinterpret_cast<const char*>(native.data()),
                      native.size() * sizeof(wchar_t));
#else
    std::string bytes = real.native();
#endif
    std::string text;
    core::Json manifest;
    if (!core::ReadFileUtf8Path(core::JoinPath(dir, "manifest.json"), &text) ||
        !core::ParseJson(text, &manifest) || !manifest.is_object()) {
      return out;
    }
    auto it = manifest.find("options_page");
    if (it == manifest.end() || !it->is_string()) return out;
    std::string page = core::SafeExtensionPagePath(it->get<std::string>());
    if (page.empty()) return out;
    out.id = core::ExtensionIdForPathBytes(bytes);
    out.url = "chrome-extension://" + out.id + "/" + page;
    return out;
  }();
  return info;
}

}  // namespace

std::string UbolSettingsUrl() { return Get().url; }
std::string UbolId() { return Get().id; }

}  // namespace birch::engine::extensions
