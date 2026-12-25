// core/ui_channel against hand-written good and bad messages (no CEF). The
// app-level checks (who may send, process separation, navigation) are the
// BIRCH_TEST=channel scenario in tests/hooks/channel_hooks.cc.
//   birch_ui_channel_tests   -> "ui-channel: <what> expected=… got=… -> PASS|FAIL"
#include <cmath>
#include <map>
#include <cstdio>
#include <string>

#include "core/asks.h"
#include "core/clear_data.h"
#include "core/extension_id.h"
#include "core/favicon_store.h"
#include "core/history.h"
#include "core/json.h"
#include "core/keybindings.h"
#include "core/settings_edit.h"
#include "core/site.h"
#include "core/site_panel.h"
#include "core/ui_channel.h"
#include "core/zoom_store.h"

namespace {

using birch::core::ui_channel::Parse;

int g_checks = 0, g_failed = 0;

void Check(const std::string& what, const std::string& expected,
           const std::string& got) {
  ++g_checks;
  bool ok = expected == got;
  if (!ok) {
    ++g_failed;
  }
  std::printf("ui-channel: %s expected=%s got=%s -> %s\n", what.c_str(),
              expected.c_str(), got.c_str(), ok ? "PASS" : "FAIL");
}

std::string Verdict(const std::string& name, const std::string& args) {
  return Parse(name, args).message ? "accepted" : "refused";
}

const char kId[] = "\"0F8FAD5B-D9CB-469F-A165-70867728950E\"";

}  // namespace

int main() {
  using birch::core::Json;
  namespace uc = birch::core::ui_channel;
  std::string id = kId;

  // Every listed name with its proper arguments is accepted.
  Check("update auto", "accepted", Verdict("update.automatic", "{\"enabled\":true}"));
  Check("update auto type", "refused", Verdict("update.automatic", "{\"enabled\":1}"));
  Check("update.check", "accepted", Verdict("update.check", "{}"));
  Check("update.install", "accepted", Verdict("update.install", "{}"));
  Check("update arbitrary path", "refused", Verdict("update.install", "{\"path\":\"/tmp/a.deb\"}"));
  Check("ui.ready", "accepted", Verdict("ui.ready", "{}"));
  Check("tab.select", "accepted", Verdict("tab.select", "{\"id\":" + id + "}"));
  Check("tab.close", "accepted", Verdict("tab.close", "{\"id\":" + id + "}"));
  Check("tab.new", "accepted", Verdict("tab.new", "{}"));
  Check("nav.back", "accepted", Verdict("nav.back", "{}"));
  Check("nav.forward", "accepted", Verdict("nav.forward", "{}"));
  Check("nav.reload", "accepted", Verdict("nav.reload", "{}"));
  Check("address.submit", "accepted",
        Verdict("address.submit", "{\"text\":\"example.com\"}"));
  Check("address.cancel", "accepted", Verdict("address.cancel", "{}"));
  Check("address.blur", "accepted", Verdict("address.blur", "{}"));
  Check("ask.answer", "accepted",
        Verdict("ask.answer", "{\"id\":" + id + ",\"allow\":true,\"silence\":false,\"text\":\"\"}"));
  Check("commandbar.query", "accepted", Verdict("commandbar.query", "{\"text\":\"cats\"}"));
  Check("commandbar.query empty text", "accepted", Verdict("commandbar.query", "{\"text\":\"\"}"));
  Check("commandbar.query control characters", "refused", Verdict("commandbar.query", "{\"text\":\"a\\u0007\"}"));
  Check("commandbar.query too long", "refused", Verdict("commandbar.query", "{\"text\":\"" + std::string(5000, 'a') + "\"}"));
  Check("commandbar.query extra key", "refused", Verdict("commandbar.query", "{\"text\":\"a\",\"path\":\"/etc\"}"));
  Check("commandbar.submit", "accepted", Verdict("commandbar.submit", "{\"text\":\"!w cats\"}"));
  Check("commandbar.submit number", "refused", Verdict("commandbar.submit", "{\"text\":3}"));
  Check("commandbar.pick", "accepted", Verdict("commandbar.pick", "{\"key\":\"tab:1\"}"));
  Check("commandbar.pick missing key", "refused", Verdict("commandbar.pick", "{}"));
  Check("commandbar.cancel", "accepted", Verdict("commandbar.cancel", "{}"));
  Check("commandbar.cancel with args", "refused", Verdict("commandbar.cancel", "{\"x\":1}"));
  Check("switcher.release", "accepted", Verdict("switcher.release", "{}"));
  Check("switcher.cancel", "accepted", Verdict("switcher.cancel", "{}"));
  Check("switcher.pick", "accepted", Verdict("switcher.pick", "{\"id\":" + id + "}"));
  Check("switcher.pick not an id", "refused", Verdict("switcher.pick", "{\"id\":\"../x\"}"));
    // Library: Downloads and History (ids only; no address, file name or path).
  for (const char* name : {"history.remove", "history.forget", "download.open", "download.show", "download.remove"}) {
    Check(std::string(name) + " with an id", "accepted", Verdict(name, "{\"id\":" + id + "}"));
    Check(std::string(name) + " without an id", "refused", Verdict(name, "{}"));
    Check(std::string(name) + " with a path", "refused", Verdict(name, "{\"path\":\"/etc/passwd\"}"));
    Check(std::string(name) + " with an id and a path", "refused",
          Verdict(name, "{\"id\":" + id + ",\"path\":\"/etc/passwd\"}"));
    Check(std::string(name) + " id not a UUID", "refused", Verdict(name, "{\"id\":\"/etc/passwd\"}"));
    Check(std::string(name) + " id as number", "refused", Verdict(name, "{\"id\":3}"));
  }
  // Peek, mini window and History row opening (ids only).
  for (const char* name : {"peek.close", "peek.expand", "peek.split", "mini.expand"}) {
    Check(std::string(name), "accepted", Verdict(name, "{}"));
    Check(std::string(name) + " with an address", "refused", Verdict(name, "{\"url\":\"https://x.example/\"}"));
    Check(std::string(name) + " with an id", "refused", Verdict(name, "{\"id\":" + id + "}"));
    Check(std::string(name) + " with a path", "refused", Verdict(name, "{\"path\":\"/etc/passwd\"}"));
    Check(std::string(name) + " with a script", "refused", Verdict(name, "{\"script\":\"alert(1)\"}"));
  }
  // Split view: a divider's drag (a phase and a number), and the sidebar's menu actions (an id).
  Check("split.drag start", "accepted", Verdict("split.drag", "{\"phase\":\"start\",\"delta\":0}"));
  Check("split.drag move", "accepted", Verdict("split.drag", "{\"phase\":\"move\",\"delta\":-37.5}"));
  Check("split.drag end", "accepted", Verdict("split.drag", "{\"phase\":\"end\",\"delta\":12}"));
  Check("split.drag unknown phase", "refused", Verdict("split.drag", "{\"phase\":\"jump\",\"delta\":1}"));
  Check("split.drag delta as text", "refused", Verdict("split.drag", "{\"phase\":\"move\",\"delta\":\"1\"}"));
  Check("split.drag delta too large", "refused", Verdict("split.drag", "{\"phase\":\"move\",\"delta\":1e9}"));
  Check("split.drag without a delta", "refused", Verdict("split.drag", "{\"phase\":\"move\"}"));
  Check("split.drag with an id", "refused", Verdict("split.drag", "{\"phase\":\"move\",\"delta\":1,\"id\":" + id + "}"));
  Check("split.drag with a path", "refused", Verdict("split.drag", "{\"phase\":\"move\",\"delta\":1,\"path\":\"/etc/passwd\"}"));
  Check("split.drag with a phase that is script", "refused", Verdict("split.drag", "{\"phase\":\"alert(1)\",\"delta\":1}"));
  for (const char* action : {"split.open", "split.separate"}) {
    const std::string full = std::string("{\"action\":\"") + action + "\",\"id\":" + id +
                             ",\"target\":\"\",\"text\":\"\",\"extra\":\"\",\"index\":0,\"value\":0}";
    Check(std::string("sidebar.action ") + action, "accepted", Verdict("sidebar.action", full));
    const std::string bad = std::string("{\"action\":\"") + action + "\",\"id\":\"https://x.example/\"" +
                            ",\"target\":\"\",\"text\":\"\",\"extra\":\"\",\"index\":0,\"value\":0}";
    Check(std::string("sidebar.action ") + action + " needs an id", "refused", Verdict("sidebar.action", bad));
    const std::string blank = std::string("{\"action\":\"") + action + "\",\"id\":\"\"" +
                              ",\"target\":\"\",\"text\":\"\",\"extra\":\"\",\"index\":0,\"value\":0}";
    Check(std::string("sidebar.action ") + action + " empty id", "refused", Verdict("sidebar.action", blank));
  }
  // Find on page: typed query text only, no control characters, short.
  Check("find.query", "accepted", Verdict("find.query", "{\"text\":\"apple\"}"));
  Check("find.query empty clears", "accepted", Verdict("find.query", "{\"text\":\"\"}"));
  Check("find.query with quotes and backticks", "accepted",
        Verdict("find.query", "{\"text\":\"a\\\"b' `c` ${d} </script>\"}"));
  Check("find.query with a control character", "refused", Verdict("find.query", "{\"text\":\"a\\u0001b\"}"));
  Check("find.query with a newline", "refused", Verdict("find.query", "{\"text\":\"a\\nb\"}"));
  Check("find.query with a NUL", "refused", Verdict("find.query", "{\"text\":\"a\\u0000b\"}"));
  Check("find.query of 256 bytes", "accepted", Verdict("find.query", "{\"text\":\"" + std::string(256, 'a') + "\"}"));
  Check("find.query of 257 bytes", "refused", Verdict("find.query", "{\"text\":\"" + std::string(257, 'a') + "\"}"));
  Check("find.query as a number", "refused", Verdict("find.query", "{\"text\":5}"));
  Check("find.query without text", "refused", Verdict("find.query", "{}"));
  Check("find.query with a case flag", "refused", Verdict("find.query", "{\"text\":\"a\",\"matchCase\":true}"));
  Check("find.query keeps the text", "a b", Parse("find.query", "{\"text\":\"a b\"}").message->text);
  for (const char* name : {"find.next", "find.previous", "find.close"}) {
    Check(std::string(name) + " with no arguments", "accepted", Verdict(name, "{}"));
    Check(std::string(name) + " with a query", "refused", Verdict(name, "{\"text\":\"x\"}"));
    Check(std::string(name) + " with a script", "refused", Verdict(name, "{\"script\":\"alert(1)\"}"));
  }
  Check("find count: empty query", "", uc::FindCountText(true, 0, 0));
  Check("find count: no match", "No matches", uc::FindCountText(false, 0, 0));
  Check("find count: n of N", "3 of 12", uc::FindCountText(false, 3, 12));
  Check("find count: first of one", "1 of 1", uc::FindCountText(false, 1, 1));
  Check("find count: total only", "12 matches", uc::FindCountText(false, 0, 12));
  Check("find count: one match, no ordinal", "1 match", uc::FindCountText(false, 0, 1));
  Check("find result json", "{\"active\":2,\"label\":\"2 of 5\",\"total\":5}", uc::FindResultJson(2, 5, "2 of 5"));
  {
    Json shown;
    const bool ok = birch::core::ParseJson(uc::FindShowJson(true, {"#112233", "bad"}, "#445566", "a\"b"), &shown);
    Check("find show json", "yes", ok && shown["private"] == true && shown["colors"].size() == 1 &&
                                         shown["text"] == "a\"b" ? "yes" : "no");
  }
  // Import from Another Browser: a browser id from a fixed list, a row id, buttons.
  for (const char* source : {"arc", "chrome", "chromium", "brave", "edge", "vivaldi", "helium", "html"}) {
    Check(std::string("import.source ") + source, "accepted",
          Verdict("import.source", std::string("{\"source\":\"") + source + "\"}"));
  }
  Check("import.source keeps the id", "brave", Parse("import.source", "{\"source\":\"brave\"}").message->text);
  Check("import.source unknown browser", "refused", Verdict("import.source", "{\"source\":\"netscape\"}"));
  Check("import.source with a path", "refused", Verdict("import.source", "{\"source\":\"/home/a/Bookmarks\"}"));
  Check("import.source with an address", "refused", Verdict("import.source", "{\"source\":\"https://a.example/\"}"));
  Check("import.source with a path key", "refused", Verdict("import.source", "{\"source\":\"arc\",\"path\":\"/tmp/x\"}"));
  Check("import.source as a number", "refused", Verdict("import.source", "{\"source\":3}"));
  Check("import.source without a source", "refused", Verdict("import.source", "{}"));
  Check("import.source upper case", "refused", Verdict("import.source", "{\"source\":\"ARC\"}"));
  Check("import.toggle with an id", "accepted", Verdict("import.toggle", "{\"id\":" + id + "}"));
  Check("import.toggle with a path", "refused", Verdict("import.toggle", "{\"id\":\"/etc/passwd\"}"));
  Check("import.toggle without an id", "refused", Verdict("import.toggle", "{}"));
  Check("import.toggle with extra keys", "refused", Verdict("import.toggle", "{\"id\":" + id + ",\"file\":\"x\"}"));
  for (const char* name : {"import.run", "import.back", "import.close"}) {
    Check(std::string(name) + " with no arguments", "accepted", Verdict(name, "{}"));
    Check(std::string(name) + " with a path", "refused", Verdict(name, "{\"path\":\"/tmp/Bookmarks\"}"));
    Check(std::string(name) + " with a script", "refused", Verdict(name, "{\"script\":\"alert(1)\"}"));
  }
  {
    Json a = {{"action", "import.open"}, {"id", ""}, {"target", ""}, {"text", ""}, {"extra", ""}, {"index", 0}, {"value", 0}};
    Check("sidebar.action import.open", "accepted", Verdict("sidebar.action", a.dump()));
    a["extra"] = "/home/a/StorableSidebar.json";
    Check("sidebar.action import.open with a file name", "refused", Verdict("sidebar.action", a.dump()));
  }
  {
    uc::ImportState st;
    st.step = "done";
    st.colors = {"#112233", "bad"};
    st.sources.push_back({"arc", "Arc", "arc", "\xF0\x9F\x8C\x88", true});
    st.entries.push_back({"0F8FAD5B-D9CB-469F-A165-70867728950E", "a\"b</script>", "3 tabs", true});
    st.summary = "12 pinned tabs";
    Json parsed;
    const bool ok = birch::core::ParseJson(uc::ImportStateJson(st), &parsed);
    Check("import state json", "yes",
          ok && parsed["step"] == "done" && parsed["colors"].size() == 1 && parsed["sources"].size() == 1 &&
                  parsed["entries"][0]["title"] == "a\"b</script>" && parsed["summary"] == "12 pinned tabs"
              ? "yes" : "no");
  }
  Check("history.open with an id", "accepted", Verdict("history.open", "{\"id\":" + id + "}"));
  Check("history.open without an id", "refused", Verdict("history.open", "{}"));
  Check("history.open with an address", "refused", Verdict("history.open", "{\"url\":\"https://x.example/\"}"));
  Check("history.open with an id and an address", "refused",
        Verdict("history.open", "{\"id\":" + id + ",\"url\":\"https://x.example/\"}"));
  Check("history.open id not a UUID", "refused", Verdict("history.open", "{\"id\":\"https://x.example/\"}"));
  Check("history.open id as number", "refused", Verdict("history.open", "{\"id\":3}"));
  Check("library.show downloads", "accepted", Verdict("library.show", "{\"section\":\"downloads\"}"));
  Check("library.show history", "accepted", Verdict("library.show", "{\"section\":\"history\"}"));
  Check("library.show archive", "accepted", Verdict("library.show", "{\"section\":\"archive\"}"));
  Check("library.show unknown section", "refused", Verdict("library.show", "{\"section\":\"settings\"}"));
  Check("library.show a path", "refused", Verdict("library.show", "{\"section\":\"/tmp\"}"));
  Check("library.show extra key", "refused", Verdict("library.show", "{\"section\":\"history\",\"id\":" + id + "}"));
  Check("library.show empty", "refused", Verdict("library.show", "{}"));
  Check("history.search", "accepted", Verdict("history.search", "{\"text\":\"swift guide\"}"));
  Check("history.search empty", "accepted", Verdict("history.search", "{\"text\":\"\"}"));
  Check("history.search at 256", "accepted", Verdict("history.search", "{\"text\":\"" + std::string(256, 'a') + "\"}"));
  Check("history.search over 256", "refused", Verdict("history.search", "{\"text\":\"" + std::string(257, 'a') + "\"}"));
  Check("history.search control character", "refused", Verdict("history.search", "{\"text\":\"a\\u0007\"}"));
  Check("history.search extra key", "refused", Verdict("history.search", "{\"text\":\"a\",\"limit\":5}"));
  Check("history.search number", "refused", Verdict("history.search", "{\"text\":1}"));
  {
    uc::ParseResult r = Parse("download.open", "{\"id\":\"0f8fad5b-d9cb-469f-a165-70867728950e\"}");
    Check("download id is uppercased", "0F8FAD5B-D9CB-469F-A165-70867728950E",
          r.message ? r.message->id : "refused");
    Check("download.open kind", "yes",
          r.message && r.message->kind == uc::Kind::kDownloadOpen ? "yes" : "no");
  }
  {
    uc::LibraryHistoryRow row;
    row.id = "0F8FAD5B-D9CB-469F-A165-70867728950E";
    row.title = "</script><img src=x onerror=alert(1)>\"'`${x}";
    row.url = "https://example.com/\"><script>1</script>";
    row.group = "Today";
    Json j;
    bool ok = birch::core::ParseJson(uc::LibraryHistoryJson({row}, "q\"", 1, "m"), &j);
    Check("history JSON keeps hostile text as text", "yes",
          ok && j["rows"][0]["title"] == row.title && j["rows"][0]["url"] == row.url &&
                  j["query"] == "q\"" ? "yes" : "no");
    uc::LibraryDownloadRow d;
    d.id = row.id;
    d.name = "<b>x</b>.pdf";
    d.state = "running";
    d.fraction = -1;
    ok = birch::core::ParseJson(uc::LibraryDownloadsJson({d}, ""), &j);
    Check("downloads JSON keeps hostile names as text", "yes",
          ok && j["rows"][0]["name"] == d.name && j["rows"][0]["fraction"] == -1 ? "yes" : "no");
    ok = birch::core::ParseJson(uc::DownloadsStateJson(1, 0.5, {d}), &j);
    Check("downloads state JSON", "yes",
          ok && j["running"] == 1 && j["rows"].size() == 1 ? "yes" : "no");
  }
  Check("names listed", "82", std::to_string(uc::Names().size()));
  {
    uc::ParseResult r =
        Parse("tab.select", "{\"id\":\"0f8fad5b-d9cb-469f-a165-70867728950e\"}");
    Check("id is uppercased", "0F8FAD5B-D9CB-469F-A165-70867728950E",
          r.message ? r.message->id : "refused");
  }

  // Unknown or malformed names.
  Check("unknown name", "refused", Verdict("file.read", "{\"path\":\"/etc/passwd\"}"));
  Check("eval-like name", "refused", Verdict("eval", "{}"));
  Check("empty name", "refused", Verdict("", "{}"));
  Check("name with upper case", "refused", Verdict("Tab.new", "{}"));
  Check("name with odd characters", "refused", Verdict("tab.new\n", "{}"));
  Check("over-long name", "refused", Verdict(std::string(64, 'a'), "{}"));

  // Malformed arguments.
  Check("not JSON", "refused", Verdict("tab.new", "{"));
  Check("array instead of object", "refused", Verdict("tab.new", "[]"));
  Check("string instead of object", "refused", Verdict("tab.new", "\"x\""));
  Check("null", "refused", Verdict("tab.new", "null"));
  Check("extra key", "refused", Verdict("tab.new", "{\"x\":1}"));
  Check("missing key", "refused", Verdict("tab.select", "{}"));
  Check("id as number", "refused", Verdict("tab.select", "{\"id\":42}"));
  Check("id not a UUID", "refused", Verdict("tab.select", "{\"id\":\"../../x\"}"));
  Check("id with extra text", "refused",
        Verdict("tab.select", "{\"id\":\"0F8FAD5B-D9CB-469F-A165-70867728950E0\"}"));
  Check("id plus extra key", "refused",
        Verdict("tab.close", "{\"id\":" + id + ",\"also\":" + id + "}"));
  Check("text as object", "refused",
        Verdict("address.submit", "{\"text\":{\"a\":1}}"));
  Check("text too long", "refused",
        Verdict("address.submit", "{\"text\":\"" + std::string(5000, 'a') + "\"}"));
  Check("text with a newline", "refused",
        Verdict("address.submit", "{\"text\":\"a\\nb\"}"));
  Check("text with NUL", "refused",
        Verdict("address.submit", "{\"text\":\"a\\u0000b\"}"));
  Check("invalid UTF-8", "refused",
        Verdict("address.submit", "{\"text\":\"\xC3\x28\"}"));
  Check("arguments over 16 KiB", "refused",
        Verdict("address.submit",
                "{\"text\":\"a\"," + std::string(17000, ' ') + "}"));
  Check("text at the limit", "accepted",
        Verdict("address.submit", "{\"text\":\"" + std::string(4096, 'a') + "\"}"));

  {
    Json a={{"action","space.select"},{"id","x"},{"target",""},{"index",0},
            {"text",""},{"extra",""},{"value",0}};
    Check("sidebar typed action","accepted",Verdict("sidebar.action",a.dump()));
    a["action"]="script.execute";
    Check("sidebar unknown action","refused",Verdict("sidebar.action",a.dump()));
    a["action"]="space.select";a["index"]=-1;
    Check("sidebar negative index","refused",Verdict("sidebar.action",a.dump()));
    a["index"]=0;a["value"]="number";
    Check("sidebar wrong number type","refused",Verdict("sidebar.action",a.dump()));
    a["value"]=0;a["injected"]=true;
    Check("sidebar extra key","refused",Verdict("sidebar.action",a.dump()));
    a.erase("injected");a["text"]="a\n";
    Check("sidebar control text","refused",Verdict("sidebar.action",a.dump()));
  }


  // The question card's answer: an id Birch made, two booleans, short text.
  {
    const std::string ok = "{\"id\":" + id + ",\"allow\":false,\"silence\":true,\"text\":\"typed\"}";
    uc::ParseResult r = Parse("ask.answer", ok);
    Check("ask.answer fields", "false|true|typed|0F8FAD5B-D9CB-469F-A165-70867728950E",
          r.message ? std::string(r.message->enabled ? "true" : "false") + "|" +
                          (r.message->silence ? "true" : "false") + "|" +
                          r.message->text + "|" + r.message->id
                    : "refused");
    Check("ask.answer without id", "refused",
          Verdict("ask.answer", "{\"allow\":true,\"silence\":false,\"text\":\"\"}"));
    Check("ask.answer id not a UUID", "refused",
          Verdict("ask.answer", "{\"id\":\"https://evil.example/\",\"allow\":true,\"silence\":false,\"text\":\"\"}"));
    Check("ask.answer allow as text", "refused",
          Verdict("ask.answer", "{\"id\":" + id + ",\"allow\":\"yes\",\"silence\":false,\"text\":\"\"}"));
    Check("ask.answer silence as number", "refused",
          Verdict("ask.answer", "{\"id\":" + id + ",\"allow\":true,\"silence\":1,\"text\":\"\"}"));
    Check("ask.answer with a path", "refused",
          Verdict("ask.answer", "{\"id\":" + id + ",\"allow\":true,\"silence\":false,\"text\":\"\",\"path\":\"/etc/passwd\"}"));
    Check("ask.answer missing text", "refused",
          Verdict("ask.answer", "{\"id\":" + id + ",\"allow\":true,\"silence\":false}"));
    Check("ask.answer text with a newline", "refused",
          Verdict("ask.answer", "{\"id\":" + id + ",\"allow\":true,\"silence\":false,\"text\":\"a\\nb\"}"));
    Check("ask.answer text too long", "refused",
          Verdict("ask.answer", "{\"id\":" + id + ",\"allow\":true,\"silence\":false,\"text\":\"" + std::string(5000, 'a') + "\"}"));
  }
  // Site controls: per-site blocking toggle, Clear Browsing Data, Forget This Site.
  {
    uc::ParseResult r = Parse("siteblock.set", "{\"id\":" + id + ",\"enabled\":false}");
    Check("siteblock.set fields", "false|0F8FAD5B-D9CB-469F-A165-70867728950E",
          r.message ? std::string(r.message->enabled ? "true" : "false") + "|" + r.message->id
                    : "refused");
    Check("siteblock.set without id", "refused", Verdict("siteblock.set", "{\"enabled\":true}"));
    Check("siteblock.set with a host instead of an id", "refused",
          Verdict("siteblock.set", "{\"id\":\"example.com\",\"enabled\":true}"));
    Check("siteblock.set enabled as text", "refused",
          Verdict("siteblock.set", "{\"id\":" + id + ",\"enabled\":\"no\"}"));
    Check("siteblock.set with a site", "refused",
          Verdict("siteblock.set", "{\"id\":" + id + ",\"enabled\":true,\"site\":\"example.com\"}"));
    Check("ubol.open takes a tab id", "0F8FAD5B-D9CB-469F-A165-70867728950E",
          Parse("ubol.open", "{\"id\":" + id + "}").message ? Parse("ubol.open", "{\"id\":" + id + "}").message->id : "refused");
    Check("ubol.open without id", "refused", Verdict("ubol.open", "{}"));
    Check("ubol.open with a url", "refused",
          Verdict("ubol.open", "{\"id\":" + id + ",\"url\":\"chrome-extension://a/b.html\"}"));
    Check("ubol.open with a page", "refused",
          Verdict("ubol.open", "{\"id\":" + id + ",\"page\":\"popup.html\"}"));
    Check("ubol.open with an address as id", "refused",
          Verdict("ubol.open", "{\"id\":\"chrome-extension://abc/dashboard.html\"}"));
    const std::string run = "{\"range\":\"day\",\"history\":true,\"siteData\":false,\"cache\":true}";
    uc::ParseResult c = Parse("clear.run", run);
    Check("clear.run fields", "day|true|false|true",
          c.message ? c.message->text + "|" + (c.message->history ? "true" : "false") + "|" +
                          (c.message->site_data ? "true" : "false") + "|" +
                          (c.message->cache ? "true" : "false")
                    : "refused");
    Check("clear.run without range", "refused",
          Verdict("clear.run", "{\"history\":true,\"siteData\":false,\"cache\":true}"));
    Check("clear.run box as number", "refused",
          Verdict("clear.run", "{\"range\":\"all\",\"history\":1,\"siteData\":false,\"cache\":true}"));
    Check("clear.run with a path", "refused",
          Verdict("clear.run", "{\"range\":\"all\",\"history\":true,\"siteData\":false,\"cache\":true,\"path\":\"/tmp\"}"));
    Check("clear.run range with a newline", "refused",
          Verdict("clear.run", "{\"range\":\"a\\nb\",\"history\":true,\"siteData\":false,\"cache\":true}"));
    Check("clear.forget", "accepted", Verdict("clear.forget", "{\"id\":" + id + "}"));
    Check("clear.forget with a URL", "refused",
          Verdict("clear.forget", "{\"id\":\"https://example.com/\"}"));
    Check("clear.forget with extra address", "refused",
          Verdict("clear.forget", "{\"id\":" + id + ",\"address\":\"https://example.com/\"}"));
    Check("websitedata.list", "accepted", Verdict("websitedata.list", "{}"));
    Check("websitedata.list with extra field", "refused",
          Verdict("websitedata.list", "{\"site\":\"example.com\"}"));
    Check("websitedata.remove", "accepted",
          Verdict("websitedata.remove", "{\"site\":\"example.com\"}"));
    Check("websitedata.remove with URL", "refused",
          Verdict("websitedata.remove", "{\"site\":\"https://example.com/\"}"));
    Check("websitedata.remove without site", "refused",
          Verdict("websitedata.remove", "{}"));
    Check("site.forget", "accepted", Verdict("site.forget", "{\"site\":\"example.com\"}"));
    Check("site.forget with an IPv6 address", "accepted", Verdict("site.forget", "{\"site\":\"2001:db8::1\"}"));
    Check("site.forget with a host and port", "refused", Verdict("site.forget", "{\"site\":\"example.com:80\"}"));
    Check("site.forget with an address", "refused", Verdict("site.forget", "{\"site\":\"http://[::1]/\"}"));
    Check("IPv6 is for site.forget only", "refused|refused",
          Verdict("websitedata.remove", "{\"site\":\"::1\"}") + "|" +
              Verdict("popup.allowsite", "{\"site\":\"::1\"}"));
    Check("site.forget with traversal", "refused",
          Verdict("site.forget", "{\"site\":\"../etc/passwd\"}"));
    Check("site.forget with extra field", "refused",
          Verdict("site.forget", "{\"site\":\"example.com\",\"extra\":1}"));
    Check("site data summary: cookies + storage", "Cookies, Local storage",
          birch::core::FormatSiteDataSummary({"cookies", "local_storage"}));
    Check("site data summary: databases + offline + cache", "Databases, Offline data, Cache",
          birch::core::FormatSiteDataSummary({"indexeddb", "websql", "service_workers", "cache_storage"}));
    Check("site data summary: fallback", "Other data",
          birch::core::FormatSiteDataSummary({"shared_storage"}));
    Check("WebsiteDataStateJson", "{\"loading\":false,\"removing\":false,\"sites\":[{\"site\":\"example.com\",\"summary\":\"Cookies\"}]}",
          birch::core::settings_edit::WebsiteDataStateJson(false, false, {{"example.com", "Cookies"}}));
  }
  // core/asks: which schemes skip the question when clicked, scheme shape,
  // what the card is sent.
  {
    namespace ak = birch::core::asks;
    Check("mailto is quiet when clicked", "yes", ak::QuietWhenClicked("mailto") ? "yes" : "no");
    Check("tel, sms, facetime too", "yes",
          ak::QuietWhenClicked("tel") && ak::QuietWhenClicked("sms") &&
                  ak::QuietWhenClicked("facetime") ? "yes" : "no");
    Check("zoommtg is never quiet", "no", ak::QuietWhenClicked("zoommtg") ? "yes" : "no");
    Check("javascript is never quiet", "no", ak::QuietWhenClicked("javascript") ? "yes" : "no");
    Check("scheme zoommtg is valid", "yes", ak::ValidScheme("zoommtg") ? "yes" : "no");
    Check("scheme with a slash", "no", ak::ValidScheme("a/b") ? "yes" : "no");
    Check("scheme starting with a digit", "no", ak::ValidScheme("1a") ? "yes" : "no");
    Check("empty scheme", "no", ak::ValidScheme("") ? "yes" : "no");
    Check("upper-case scheme", "no", ak::ValidScheme("Zoom") ? "yes" : "no");
    Check("over-long scheme", "no", ak::ValidScheme(std::string(40, 'a')) ? "yes" : "no");
    Check("shorten drops control characters", "ab\ncd", ak::Shorten(std::string("a\x01" "b\ncd\x7f"), 50));
    Check("shorten keeps characters whole", "a\xC3\xA9", ak::Shorten("a\xC3\xA9\xC3\xA9", 3));
    ak::Grants g;
    g.AllowApp("a.example", "zoommtg");
    Check("grant is per site and scheme", "yes|no|no",
          std::string(g.HasApp("a.example", "zoommtg") ? "yes" : "no") + "|" +
              (g.HasApp("b.example", "zoommtg") ? "yes" : "no") + "|" +
              (g.HasApp("a.example", "vscode") ? "yes" : "no"));
    g.AllowDownload("a.example");
    Check("download grant is per site", "yes|no",
          std::string(g.HasDownload("a.example") ? "yes" : "no") + "|" +
              (g.HasDownload("b.example") ? "yes" : "no"));
    Check("media wording: camera", "camera", ak::MediaWhat(true, false));
    Check("media wording: microphone", "microphone", ak::MediaWhat(false, true));
    Check("media wording: both", "camera and microphone", ak::MediaWhat(true, true));
    Check("media wording: neither", "", ak::MediaWhat(false, false));
    const std::string mk = ak::MediaKey("https://meet.example:443", "host.example", "camera");
    Check("media answers start unasked", "-1", std::to_string(g.Media(mk)));
    g.RememberMedia(mk, true);
    g.RememberMedia(ak::MediaKey("https://meet.example:443", "host.example", "microphone"), false);
    Check("a yes and a no are both remembered, per what", "1|0", std::to_string(g.Media(mk)) + "|" +
          std::to_string(g.Media(ak::MediaKey("https://meet.example:443", "host.example", "microphone"))));
    Check("the page it is embedded in matters", "-1", std::to_string(g.Media(
          ak::MediaKey("https://meet.example:443", "other.example", "camera"))));
    Check("so does the origin's port", "-1", std::to_string(g.Media(
          ak::MediaKey("https://meet.example:8443", "host.example", "camera"))));
    ak::Request rq;
    rq.id = "x";
    rq.kind = ak::Kind::kDialog;
    rq.message = "</script><img src=x onerror=alert(1)>";
    Json j;
    bool parsed = birch::core::ParseJson(ak::RequestJson(rq), &j);
    Check("card JSON keeps hostile text as text", "yes",
          parsed && j["message"] == rq.message && j["kind"] == "dialog" ? "yes" : "no");
    rq.kind = ak::Kind::kPermission;
    rq.what = "location";
    rq.top = "</script>";
    parsed = birch::core::ParseJson(ak::RequestJson(rq), &j);
    Check("permission card carries what and the page it is part of", "yes",
          parsed && j["kind"] == "permission" && j["what"] == "location" && j["top"] == "</script>" ? "yes" : "no");
  }

  // App -> UI: page-controlled text stays a JSON string value.
  {
    uc::SidebarState s;
    birch::core::SidebarRow row;
    row.item_id = "0F8FAD5B-D9CB-469F-A165-70867728950E";
    row.target_id = row.item_id;
    row.title = "</script><img src=x onerror=alert(1)>\"'`${x}";
    s.rows.push_back(row);
    s.colors = {"#FFAA00", "javascript:alert(1)"};
    std::string json = uc::SidebarStateJson(s);
    Json parsed;
    bool ok = birch::core::ParseJson(json, &parsed);
    Check("state is JSON", "yes", ok ? "yes" : "no");
    Check("hostile title round-trips as text", "yes",
          ok && parsed["rows"][0]["title"] == row.title ? "yes" : "no");
    Check("only #RRGGBB colours pass", "1",
          ok ? std::to_string(parsed["space"]["colors"].size()) : "x");
  }
  {
    uc::PeekState ps;
    ps.mode = "mini";
    ps.host = "</script><b>x</b>";
    ps.title = "\"'`${x}";
    ps.colors = {"#FFAA00", "javascript:alert(1)"};
    Json parsed;
    bool ok = birch::core::ParseJson(uc::PeekStateJson(ps), &parsed);
    Check("peek state is JSON", "yes", ok ? "yes" : "no");
    Check("peek host round-trips as text", "yes", ok && parsed["host"] == ps.host ? "yes" : "no");
    Check("peek state only #RRGGBB colours", "1", ok ? std::to_string(parsed["colors"].size()) : "x");
    ps.mode = "<x>";
    ok = birch::core::ParseJson(uc::PeekStateJson(ps), &parsed);
    Check("peek mode is one of three words", "peek", ok ? parsed["mode"].get<std::string>() : "x");
    ps.mode = "popup";
    ok = birch::core::ParseJson(uc::PeekStateJson(ps), &parsed);
    Check("a sign-in pop-up's strip has its own mode", "popup", ok ? parsed["mode"].get<std::string>() : "x");
    ps.window_controls = true;
    ok = birch::core::ParseJson(uc::PeekStateJson(ps), &parsed);
    Check("caption buttons belong to a private window's strip only", "no",
          ok && parsed["windowControls"] == true ? "yes" : "no");
    ps.mode = "private";
    ok = birch::core::ParseJson(uc::PeekStateJson(ps), &parsed);
    Check("a private window's strip has its own mode", "private|yes",
          ok ? parsed["mode"].get<std::string>() + "|" + (parsed["windowControls"] == true ? "yes" : "no") : "x");
  }
  {
    // Site icons: only valid hosts and real PNG bytes reach the sidebar.
    const std::string png = std::string("\x89PNG\r\n\x1a\n", 8) + "abc";
    std::map<std::string, std::string> icons = {
        {"example.com", png}, {"bad host", png}, {"not-png.example", "GIF89a....."}};
    Json parsed;
    bool ok = birch::core::ParseJson(uc::IconsJson(true, icons), &parsed);
    Check("icons are JSON with the reset flag", "yes", ok && parsed["reset"] == true ? "yes" : "no");
    Check("only valid hosts with PNG bytes", "1", ok ? std::to_string(parsed["icons"].size()) : "x");
    Check("an icon is a base64 PNG data address", "data:image/png;base64,iVBORw0KGgphYmM=",
          ok ? parsed["icons"].value("example.com", std::string()) : "x");

    birch::core::FaviconStore store("");
    store.Put("Docs.Example.com", png, 1000);
    store.Put("other.org", png, 2000);
    store.Put("../escape", png, 2000);
    store.Put("gif.example", "GIF89a.....", 2000);
    Check("hosts are lowercased; bad hosts and non-PNG refused", "yes|no|no",
          std::string(store.Get("docs.example.com") ? "yes" : "no") + "|" +
          (store.Get("../escape") ? "yes" : "no") + "|" + (store.Get("gif.example") ? "yes" : "no"));
    Check("Forget This Site removes only that site's icons", "1",
          std::to_string(store.Forget(0, "example.com")));
    Check("clearing a range keeps older icons", "0|yes",
          std::to_string(store.Forget(2001, "")) + "|" + (store.Get("other.org") ? "yes" : "no"));
    Check("clearing all time removes the rest", "1", std::to_string(store.Forget(0, "")));
  }
  {
    // The media player's messages: no ids or page values, only a direction.
    Check("media.toggle takes nothing", "ok", uc::Parse("media.toggle", "{}").message ? "ok" : "refused");
    Check("media.toggle refuses extra keys", "refused",
          uc::Parse("media.toggle", "{\"id\":\"x\"}").message ? "ok" : "refused");
    Check("media.seek takes a direction", "yes",
          uc::Parse("media.seek", "{\"forward\":true}").message &&
          uc::Parse("media.seek", "{\"forward\":true}").message->enabled ? "yes" : "no");
    Check("media.seek refuses a number of seconds", "refused",
          uc::Parse("media.seek", "{\"forward\":15}").message ? "ok" : "refused");
    Check("media.mute and media.select take nothing", "ok|ok",
          std::string(uc::Parse("media.mute", "{}").message ? "ok" : "refused") + "|" +
          (uc::Parse("media.select", "{}").message ? "ok" : "refused"));
    uc::MediaPlayerState ms;
    ms.title = "</script>t";
    ms.host = "example.com";
    Json parsed;
    bool ok = birch::core::ParseJson(uc::MediaStateJson(ms), &parsed);
    Check("a hidden player sends no title", "yes", ok && parsed["title"] == "" ? "yes" : "no");
    ms.shown = true;
    ok = birch::core::ParseJson(uc::MediaStateJson(ms), &parsed);
    Check("a shown player's title round-trips as text", "yes", ok && parsed["title"] == ms.title ? "yes" : "no");
  }
  {
    uc::SplitState ss;
    ss.stacked = true;
    ss.background = "#112233";
    Json parsed;
    bool ok = birch::core::ParseJson(uc::SplitStateJson(ss), &parsed);
    Check("split state is JSON", "yes", ok ? "yes" : "no");
    Check("split state fields", "true|false|#112233", ok ? std::string(parsed["stacked"].get<bool>() ? "true" : "false") + "|" +
          (parsed["private"].get<bool>() ? "true" : "false") + "|" + parsed["background"].get<std::string>() : "x");
    // A split row carries its panes' ids only.
    birch::core::SidebarRow row;
    row.kind = birch::core::SidebarRow::Kind::kSplit;
    row.item_id = std::string("00000000-0000-4000-8000-000000000001");
    row.panes = {std::string("00000000-0000-4000-8000-000000000001"), std::string("00000000-0000-4000-8000-000000000001")};
    uc::SidebarState state;
    state.rows = {row};
    ok = birch::core::ParseJson(uc::SidebarStateJson(state), &parsed);
    Check("split row lists its panes", "2", ok ? std::to_string(parsed["rows"][0]["panes"].size()) : "x");
    Check("row live-state defaults", "false|false|", ok ? std::string(parsed["rows"][0]["asleep"].get<bool>() ? "true" : "false") + "|" +
          (parsed["rows"][0]["loading"].get<bool>() ? "true" : "false") + "|" + parsed["rows"][0]["host"].get<std::string>() : "x");
    state.rows[0].asleep = true;
    state.rows[0].loading = true;
    state.rows[0].host = "</script>\"x.cc";
    ok = birch::core::ParseJson(uc::SidebarStateJson(state), &parsed);
    Check("row live-state fields round-trip as data", "true|true|yes",
          ok ? std::string(parsed["rows"][0]["asleep"].get<bool>() ? "true" : "false") + "|" +
               (parsed["rows"][0]["loading"].get<bool>() ? "true" : "false") + "|" +
               (parsed["rows"][0]["host"] == state.rows[0].host ? "yes" : "no") : "x");
  }
  {
    Json parsed;
    bool ok = birch::core::ParseJson(uc::SidebarBackdropJson(true, 1320, 860, -246, 4), &parsed);
    Check("sidebar backdrop is plain numbers", "window|1320x860|-246,4",
          ok ? parsed["space"].get<std::string>() + "|" + std::to_string(parsed["window"]["width"].get<int>()) + "x" +
               std::to_string(parsed["window"]["height"].get<int>()) + "|" + std::to_string(parsed["origin"]["x"].get<int>()) +
               "," + std::to_string(parsed["origin"]["y"].get<int>()) : "x");
    ok = birch::core::ParseJson(uc::SidebarBackdropJson(true, 1320, 860, 0, 4, 4, 856, 8), &parsed);
    Check("sidebar backdrop says where the card's edge runs", "4|856|8",
          ok ? std::to_string(parsed["card"]["top"].get<int>()) + "|" + std::to_string(parsed["card"]["bottom"].get<int>()) +
               "|" + std::to_string(parsed["card"]["radius"].get<int>()) : "x");
    ok = birch::core::ParseJson(uc::SidebarBackdropJson(false, 800, 600, 0, 0), &parsed);
    Check("floating sidebar paints its own box", "own", ok ? parsed["space"].get<std::string>() : "x");
  }
  Check("extension id of a known path", "cofgkkdgpfdilddleipdhopfbofennlf",
        birch::core::ExtensionIdForPathBytes("/tmp/x"));
  Check("safe extension page", "dashboard.html", birch::core::SafeExtensionPagePath("dashboard.html"));
  for (const char* bad : {"../a.html", "/a.html", "a.html?x=1", "https://x/a", "a b", "", "a//b"}) {
    Check(std::string("unsafe extension page ") + bad, "", birch::core::SafeExtensionPagePath(bad));
  }
  {
    using birch::core::ExtensionNavigationAllowed;
    const std::string x = "chrome-extension://abcdefghijklmnopabcdefghijklmnop/dashboard.html";
    auto yn = [](bool b) { return std::string(b ? "yes" : "no"); };
    Check("web page to extension page", "no", yn(ExtensionNavigationAllowed("https://a.example/", x, false)));
    Check("web page to web page", "yes", yn(ExtensionNavigationAllowed("https://a.example/", "https://b.example/", false)));
    Check("Birch's own load to extension page", "yes", yn(ExtensionNavigationAllowed("https://a.example/", x, true)));
    Check("extension page to its own page", "yes",
          yn(ExtensionNavigationAllowed(x, "chrome-extension://abcdefghijklmnopabcdefghijklmnop/popup.html?a=1", false)));
    Check("extension page to another extension", "no",
          yn(ExtensionNavigationAllowed(x, "chrome-extension://bbcdefghijklmnopabcdefghijklmnop/a.html", false)));
    Check("lookalike host prefix is not the same extension", "no",
          yn(ExtensionNavigationAllowed(x, "chrome-extension://abcdefghijklmnopabcdefghijklmnopq/a.html", false)));
  }

  // ---- Settings window: every message names a known setting and a typed, in-range value ----
  {
    auto accepted = [](const std::string& name, const std::string& args) { return Verdict(name, args); };
    for (const char* b : {"httpsFirst", "stripTrackingParameters", "controlTabUsesRecency", "emptyCacheOnQuit", "sidebarHoverWhenInactive"}) {
      Check(std::string("settings.bool ") + b, "accepted", accepted("settings.bool", std::string("{\"setting\":\"") + b + "\",\"enabled\":true}"));
    }
    Check("settings.bool keeps name and value", "httpsFirst/false",
          [] { auto r = Parse("settings.bool", "{\"setting\":\"httpsFirst\",\"enabled\":false}"); return r.message ? r.message->text + "/" + (r.message->enabled ? "true" : "false") : std::string("x"); }());
    Check("settings.bool unknown setting", "refused", accepted("settings.bool", "{\"setting\":\"blockAds\",\"enabled\":true}"));
    Check("settings.bool a number setting", "refused", accepted("settings.bool", "{\"setting\":\"archiveAfterHours\",\"enabled\":true}"));
    Check("settings.bool value as text", "refused", accepted("settings.bool", "{\"setting\":\"httpsFirst\",\"enabled\":\"true\"}"));
    Check("settings.bool value as number", "refused", accepted("settings.bool", "{\"setting\":\"httpsFirst\",\"enabled\":1}"));
    Check("settings.bool extra key", "refused", accepted("settings.bool", "{\"setting\":\"httpsFirst\",\"enabled\":true,\"path\":\"/tmp\"}"));
    Check("settings.bool missing value", "refused", accepted("settings.bool", "{\"setting\":\"httpsFirst\"}"));
    Check("settings.bool a path as the name", "refused", accepted("settings.bool", "{\"setting\":\"/etc/passwd\",\"enabled\":true}"));
    Check("settings.number sleep", "accepted", accepted("settings.number", "{\"setting\":\"sleepTabsAfterMinutes\",\"value\":120}"));
    Check("settings.number sleep never", "accepted", accepted("settings.number", "{\"setting\":\"sleepTabsAfterMinutes\",\"value\":0}"));
    Check("settings.number sleep negative", "refused", accepted("settings.number", "{\"setting\":\"sleepTabsAfterMinutes\",\"value\":-1}"));
    Check("settings.number sleep too large", "refused", accepted("settings.number", "{\"setting\":\"sleepTabsAfterMinutes\",\"value\":43201}"));
    Check("settings.number archive", "accepted", accepted("settings.number", "{\"setting\":\"archiveAfterHours\",\"value\":48}"));
    Check("settings.number archive too large", "refused", accepted("settings.number", "{\"setting\":\"archiveAfterHours\",\"value\":9000}"));
    Check("settings.number history", "accepted", accepted("settings.number", "{\"setting\":\"removeHistoryAfterDays\",\"value\":30}"));
    Check("settings.number history too large", "refused", accepted("settings.number", "{\"setting\":\"removeHistoryAfterDays\",\"value\":4000}"));
    Check("settings.number reveal width low edge", "accepted", accepted("settings.number", "{\"setting\":\"sidebarHoverEdgeWidth\",\"value\":2}"));
    Check("settings.number reveal width too small", "refused", accepted("settings.number", "{\"setting\":\"sidebarHoverEdgeWidth\",\"value\":1}"));
    Check("settings.number reveal width too large", "refused", accepted("settings.number", "{\"setting\":\"sidebarHoverEdgeWidth\",\"value\":81}"));
    Check("settings.number overshoot", "accepted", accepted("settings.number", "{\"setting\":\"sidebarOvershootReach\",\"value\":300}"));
    Check("settings.number overshoot too large", "refused", accepted("settings.number", "{\"setting\":\"sidebarOvershootReach\",\"value\":301}"));
    Check("settings.number hide delay", "accepted", accepted("settings.number", "{\"setting\":\"sidebarHideDelay\",\"value\":0.12}"));
    Check("settings.number hide delay too large", "refused", accepted("settings.number", "{\"setting\":\"sidebarHideDelay\",\"value\":2.5}"));
    Check("settings.number slide", "accepted", accepted("settings.number", "{\"setting\":\"sidebarAnimationDuration\",\"value\":1}"));
    Check("settings.number slide too large", "refused", accepted("settings.number", "{\"setting\":\"sidebarAnimationDuration\",\"value\":1.01}"));
    Check("settings.number as text", "refused", accepted("settings.number", "{\"setting\":\"sleepTabsAfterMinutes\",\"value\":\"120\"}"));
    Check("settings.number a bool setting", "refused", accepted("settings.number", "{\"setting\":\"httpsFirst\",\"value\":1}"));
    Check("settings.number unknown setting", "refused", accepted("settings.number", "{\"setting\":\"settingsVersion\",\"value\":3}"));
    const std::string good = "https://duckduckgo.com/?q=%s";
    Check("settings.search", "accepted", accepted("settings.search", "{\"name\":\"DuckDuckGo\",\"template\":\"" + good + "\"}"));
    Check("settings.search keeps name and template", "DuckDuckGo|" + good,
          [&] { auto r = Parse("settings.search", "{\"name\":\"DuckDuckGo\",\"template\":\"" + good + "\"}"); return r.message ? r.message->target + "|" + r.message->text : std::string("x"); }());
    for (const char* bad : {"http://duckduckgo.com/?q=%s", "https://duckduckgo.com/?q=", "javascript:alert(%s)",
                            "file:///etc/passwd?%s", "https://%s.example/", "https://user@a.example/?q=%s",
                            "https:///?q=%s", "https://a.example/?q=%s and more", "//a.example/?q=%s",
                            "https://a.example/\\\\x?q=%s", "data:text/html,%s", ""}) {
      Json args = {{"name", "X"}, {"template", bad}};
      Check(std::string("settings.search refuses ") + bad, "refused", accepted("settings.search", args.dump()));
    }
    Check("settings.search too long", "refused",
          accepted("settings.search", Json({{"name", "X"}, {"template", "https://a.example/?q=%s&" + std::string(600, 'a')}}).dump()));
    Check("settings.search empty name", "refused", accepted("settings.search", "{\"name\":\"\",\"template\":\"" + good + "\"}"));
    Check("settings.search blank name", "refused", accepted("settings.search", "{\"name\":\"   \",\"template\":\"" + good + "\"}"));
    Check("settings.search long name", "refused", accepted("settings.search", Json({{"name", std::string(49, 'n')}, {"template", good}}).dump()));
    Check("settings.search control character in the name", "refused", accepted("settings.search", Json({{"name", "a\nb"}, {"template", good}}).dump()));
    Check("settings.search extra key", "refused", accepted("settings.search", "{\"name\":\"A\",\"template\":\"" + good + "\",\"x\":1}"));
    Check("settings.blocked.remove", "accepted", accepted("settings.blocked.remove", "{\"site\":\"example.com\"}"));
    Check("settings.blocked.remove an address", "refused", accepted("settings.blocked.remove", "{\"site\":\"https://example.com/\"}"));
    Check("settings.blocked.remove a path", "refused", accepted("settings.blocked.remove", "{\"site\":\"/etc/passwd\"}"));
    Check("settings.blocked.remove empty", "refused", accepted("settings.blocked.remove", "{\"site\":\"\"}"));
    Check("settings.blocked.remove uppercase", "refused", accepted("settings.blocked.remove", "{\"site\":\"Example.com\"}"));
    for (const char* name : {"settings.close", "settings.clear", "settings.import", "settings.ubol", "settings.freememory", "shortcut.resetall"}) {
      Check(std::string(name) + " takes nothing", "accepted", accepted(name, "{}"));
      Check(std::string(name) + " refuses arguments", "refused", accepted(name, "{\"path\":\"/tmp/x\"}"));
    }
    for (const char* sec : {"general", "privacy", "websites", "tabs", "sidebar", "memory", "extensions", "shortcuts", "updates"}) {
      Check(std::string("settings.section ") + sec, "accepted", accepted("settings.section", std::string("{\"section\":\"") + sec + "\"}"));
    }
    Check("settings.section unknown", "refused", accepted("settings.section", "{\"section\":\"downloads\"}"));
    Check("settings.section the Mac's id for Memory & Storage", "refused", accepted("settings.section", "{\"section\":\"memory-storage\"}"));
    // Websites ▸ Page Display (spec 3.0.0) and Link Previews.
    Check("settings.number default zoom", "accepted", accepted("settings.number", "{\"setting\":\"defaultPageZoom\",\"value\":1.25}"));
    Check("settings.number default zoom too small", "refused", accepted("settings.number", "{\"setting\":\"defaultPageZoom\",\"value\":0.2}"));
    Check("settings.number default zoom too large", "refused", accepted("settings.number", "{\"setting\":\"defaultPageZoom\",\"value\":4}"));
    Check("settings.number minimum font size", "accepted", accepted("settings.number", "{\"setting\":\"minimumFontSize\",\"value\":16}"));
    Check("settings.number minimum font size none", "accepted", accepted("settings.number", "{\"setting\":\"minimumFontSize\",\"value\":0}"));
    Check("settings.number minimum font size negative", "refused", accepted("settings.number", "{\"setting\":\"minimumFontSize\",\"value\":-1}"));
    Check("settings.number minimum font size too large", "refused", accepted("settings.number", "{\"setting\":\"minimumFontSize\",\"value\":73}"));
    Check("settings.bool previews from every tab", "accepted", accepted("settings.bool", "{\"setting\":\"peekLinksFromAllTabs\",\"enabled\":false}"));
    Check("settings.bool previews from pinned tabs", "accepted", accepted("settings.bool", "{\"setting\":\"peekLinksFromPinnedTabs\",\"enabled\":true}"));
    Check("settings.zoom.resetall", "accepted", accepted("settings.zoom.resetall", "{}"));
    Check("settings.zoom.resetall with a site", "refused", accepted("settings.zoom.resetall", "{\"site\":\"a.example\"}"));
    for (const char* name : {"settings.history", "settings.cache.empty", "settings.defaultbrowser"}) {
      Check(std::string(name) + " takes nothing", "accepted", accepted(name, "{}"));
      Check(std::string(name) + " refuses arguments", "refused", accepted(name, "{\"path\":\"/tmp/x\"}"));
    }
    Check("settings.bool searchSuggestions", "accepted", accepted("settings.bool", "{\"setting\":\"searchSuggestions\",\"enabled\":true}"));
    Check("settings.bool blockCookieNotices", "accepted", accepted("settings.bool", "{\"setting\":\"blockCookieNotices\",\"enabled\":true}"));
    Check("settings.bool externalLinksOpenInMiniWindow", "accepted", accepted("settings.bool", "{\"setting\":\"externalLinksOpenInMiniWindow\",\"enabled\":false}"));
    for (const char* name : {"settings.list.add", "settings.list.remove"}) {
      const std::string n = name;
      Check(n + " a site", "accepted", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":\"example.org\"}"));
      Check(n + " a bare name", "accepted", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":\"google\"}"));
      Check(n + " another list", "refused", accepted(name, "{\"list\":\"blockingDisabledSites\",\"site\":\"example.org\"}"));
      Check(n + " a list that does not exist", "refused", accepted(name, "{\"list\":\"../x\",\"site\":\"example.org\"}"));
      Check(n + " an address", "refused", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":\"https://example.org/\"}"));
      Check(n + " a path", "refused", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":\"/etc/passwd\"}"));
      Check(n + " uppercase", "refused", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":\"Example.org\"}"));
      Check(n + " a script", "refused", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":\"alert(1)\"}"));
      Check(n + " missing the site", "refused", accepted(name, "{\"list\":\"peekExcludedSites\"}"));
      Check(n + " an extra key", "refused", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":\"a.org\",\"x\":1}"));
      Check(n + " the site as a number", "refused", accepted(name, "{\"list\":\"peekExcludedSites\",\"site\":5}"));
    }
    Check("settings.list.add keeps list and site", "peekExcludedSites|example.org",
          [] { auto r = Parse("settings.list.add", "{\"list\":\"peekExcludedSites\",\"site\":\"example.org\"}");
               return r.message ? r.message->target + "|" + r.message->text : std::string("x"); }());
    Check("shortcut.set", "accepted", accepted("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"ctrl+shift+j\"}"));
    Check("shortcut.set keeps both", "tab.new|ctrl+shift+j",
          [] { auto r = Parse("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"ctrl+shift+j\"}"); return r.message ? r.message->target + "|" + r.message->text : std::string("x"); }());
    Check("shortcut.set remove", "accepted", accepted("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"\"}"));
    Check("shortcut.set unknown command", "refused", accepted("shortcut.set", "{\"command\":\"tab.explode\",\"stroke\":\"ctrl+j\"}"));
    Check("shortcut.set a path as the command", "refused", accepted("shortcut.set", "{\"command\":\"../x\",\"stroke\":\"ctrl+j\"}"));
    Check("shortcut.set a chord", "refused", accepted("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"ctrl+k ctrl+t\"}"));
    Check("shortcut.set not normalized", "refused", accepted("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"Ctrl+J\"}"));
    Check("shortcut.set text instead of a stroke", "refused", accepted("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"https://a.example/\"}"));
    Check("shortcut.set a script", "refused", accepted("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"ctrl+alert(1)\"}"));
    Check("shortcut.set extra key", "refused", accepted("shortcut.set", "{\"command\":\"tab.new\",\"stroke\":\"ctrl+j\",\"url\":\"x\"}"));
    Check("shortcut.reset", "accepted", accepted("shortcut.reset", "{\"command\":\"tab.new\"}"));
    Check("shortcut.reset unknown command", "refused", accepted("shortcut.reset", "{\"command\":\"nope\"}"));
    Check("shortcut.record on", "accepted", accepted("shortcut.record", "{\"enabled\":true}"));
    Check("shortcut.record as text", "refused", accepted("shortcut.record", "{\"enabled\":\"yes\"}"));
    // The sidebar's menu opens the window by an action that carries nothing else.
    Check("sidebar.action settings.open", "accepted",
          accepted("sidebar.action", "{\"action\":\"settings.open\",\"id\":\"\",\"target\":\"\",\"text\":\"\",\"extra\":\"\",\"index\":0,\"value\":0}"));
    Check("sidebar.action settings.open with a text", "refused",
          accepted("sidebar.action", "{\"action\":\"settings.open\",\"id\":\"\",\"target\":\"\",\"text\":\"x\",\"extra\":\"\",\"index\":0,\"value\":0}"));
  }
  // ---- core/zoom_store: per-site zoom (zoom.json) ----
  {
    using birch::core::ZoomStore;
    auto f2 = [](double v) { char b[16]; std::snprintf(b, sizeof b, "%.3f", v); return std::string(b); };
    ZoomStore z;  // memory only
    Check("zoom: a site without its own uses the default", "1.250", f2(z.Level("a.example", 1.25)));
    Check("zoom: set a level", "yes", z.Set("a.example", 1.375, 1.25) ? "yes" : "no");
    Check("zoom: the site keeps it", "1.375", f2(z.Level("a.example", 1.25)));
    Check("zoom: another site keeps the default", "1.250", f2(z.Level("b.example", 1.25)));
    Check("zoom: one site counted", "1", std::to_string(z.site_count()));
    Check("zoom: the default itself is not kept", "0", [&] { z.Set("a.example", 1.25, 1.25); return std::to_string(z.site_count()); }());
    Check("zoom: within 0.01 of the default counts as it", "0", [&] { z.Set("a.example", 1.255, 1.25); return std::to_string(z.site_count()); }());
    Check("zoom: clamped to 300 %", "3.000", [&] { z.Set("a.example", 9, 1); return f2(z.Level("a.example", 1)); }());
    Check("zoom: clamped to 30 %", "0.300", [&] { z.Set("a.example", 0.01, 1); return f2(z.Level("a.example", 1)); }());
    Check("zoom: a host that cannot be a key", "no", z.Set("A.example/x", 1.5, 1) ? "yes" : "no");
    Check("zoom: an IPv6 host", "yes", z.Set("[::1]", 1.5, 1) ? "yes" : "no");
    Check("zoom: in by the Mac's step", "1.100", f2(ZoomStore::ZoomIn(1)));
    Check("zoom: out by the Mac's step", "0.909", f2(ZoomStore::ZoomOut(1)));
    Check("zoom: never past 300 %", "3.000", f2(ZoomStore::ZoomIn(2.9)));
    Check("zoom: Chromium's level for 100 %", "0.000", f2(ZoomStore::CefLevel(1)));
    Check("zoom: Chromium's level for 120 %", "1.000", f2(ZoomStore::CefLevel(1.2)));
    Check("zoom: back from Chromium's level", "1.250", f2(ZoomStore::FromCefLevel(ZoomStore::CefLevel(1.25))));
    Check("zoom: Forget This Site takes every host on it", "1", [&] {
      ZoomStore f;
      f.Set("www.a.example", 1.5, 1); f.Set("docs.a.example", 1.5, 1); f.Set("b.example", 1.5, 1);
      f.Forget("a.example");
      return std::to_string(f.site_count());
    }());
    Check("zoom: Reset All", "0", [&] { z.ResetAll(); return std::to_string(z.site_count()); }());
    std::map<std::string, double> d;
    Check("zoom.json decodes", "yes", ZoomStore::Decode("{\"a.example\": 1.5, \"b.example\": 0.75}", &d) && d.size() == 2 ? "yes" : "no");
    Check("zoom.json: a text level fails the file", "no", ZoomStore::Decode("{\"a.example\": \"1.5\"}", &d) ? "yes" : "no");
    Check("zoom.json: a level out of range fails the file", "no", ZoomStore::Decode("{\"a.example\": 7}", &d) ? "yes" : "no");
    Check("zoom.json: a bad host fails the file", "no", ZoomStore::Decode("{\"../x\": 1.5}", &d) ? "yes" : "no");
    Check("zoom.json: not an object", "no", ZoomStore::Decode("[1]", &d) ? "yes" : "no");
    ZoomStore e;
    e.Set("a.example", 1.5, 1);
    Check("zoom.json encodes sorted with the default left out", "{\n  \"a.example\": 1.5\n}\n", e.Encode());
  }

  // ---- core/settings_edit: the rules behind them ----
  {
    namespace se = birch::core::settings_edit;
    birch::core::Settings s;
    Check("apply bool", "false", se::ApplyBool(&s, "httpsFirst", false) && !s.httpsFirst ? "false" : "x");
    Check("apply bool searchSuggestions", "true", se::ApplyBool(&s, "searchSuggestions", true) && s.searchSuggestions ? "true" : "x");
    Check("apply bool blockCookieNotices", "true", se::ApplyBool(&s, "blockCookieNotices", true) && s.blockCookieNotices ? "true" : "x");
    Check("apply bool externalLinksOpenInMiniWindow", "false",
          se::ApplyBool(&s, "externalLinksOpenInMiniWindow", false) && !s.externalLinksOpenInMiniWindow ? "false" : "x");
    Check("apply bool unknown", "no", se::ApplyBool(&s, "blockAds", false) ? "yes" : "no");
    Check("apply number", "30", se::ApplyNumber(&s, "removeHistoryAfterDays", 30) ? std::to_string(static_cast<int>(s.removeHistoryAfterDays)) : "x");
    Check("apply number out of range keeps the value", "30",
          [&] { se::ApplyNumber(&s, "removeHistoryAfterDays", 99999); return std::to_string(static_cast<int>(s.removeHistoryAfterDays)); }());
    Check("apply number NaN", "no", se::ApplyNumber(&s, "sleepTabsAfterMinutes", std::nan("")) ? "yes" : "no");
    Check("apply default zoom", "1.25", se::ApplyNumber(&s, "defaultPageZoom", 1.25) ? std::to_string(s.defaultPageZoom).substr(0, 4) : "x");
    Check("apply minimum font size", "14", se::ApplyNumber(&s, "minimumFontSize", 14) ? std::to_string(static_cast<int>(s.minimumFontSize)) : "x");
    Check("apply previews off", "no", se::ApplyBool(&s, "peekLinksFromAllTabs", false) && !s.peekLinksFromAllTabs ? "no" : "x");
    {
      birch::core::Settings l;
      const size_t n = l.peekExcludedSites.size();
      Check("list add", "yes", se::ListAdd(&l, "peekExcludedSites", "example.org") && l.peekExcludedSites.size() == n + 1 ? "yes" : "no");
      Check("list add twice keeps one", "yes", se::ListAdd(&l, "peekExcludedSites", "example.org") && l.peekExcludedSites.size() == n + 1 ? "yes" : "no");
      Check("list remove", "yes", se::ListRemove(&l, "peekExcludedSites", "google") && l.peekExcludedSites.size() == n ? "yes" : "no");
      Check("list remove a site not there", "no", se::ListRemove(&l, "peekExcludedSites", "google") ? "yes" : "no");
      Check("list add to another list", "no", se::ListAdd(&l, "blockingDisabledSites", "a.org") ? "yes" : "no");
      Check("list add an address", "no", se::ListAdd(&l, "peekExcludedSites", "https://a.org/") ? "yes" : "no");
    }
    Check("site valid", "yes", se::ValidSite("sub.example-site.co.uk") ? "yes" : "no");
    Check("site with a slash", "no", se::ValidSite("a.com/b") ? "yes" : "no");
    Check("site with a leading dot", "no", se::ValidSite(".a.com") ? "yes" : "no");
    birch::core::Keybindings keys(birch::core::Keybindings::PcDefaults());
    auto verdict = [&](const std::string& cmd, const std::string& stroke) {
      se::ShortcutCheck c = se::CheckShortcut(keys, cmd, stroke);
      switch (c.verdict) {
        case se::ShortcutVerdict::kOk: return std::string("ok");
        case se::ShortcutVerdict::kUnknownCommand: return std::string("unknown");
        case se::ShortcutVerdict::kBadStroke: return std::string("bad");
        case se::ShortcutVerdict::kNoModifier: return std::string("nomod");
        case se::ShortcutVerdict::kSuperKey: return std::string("super");
        case se::ShortcutVerdict::kReserved: return std::string("reserved");
        case se::ShortcutVerdict::kInUse: return std::string("inuse:" + c.other_command);
      }
      return std::string("?");
    };
    Check("shortcut free stroke", "ok", verdict("tab.new", "ctrl+shift+j"));
    Check("shortcut removal", "ok", verdict("tab.new", ""));
    Check("shortcut its own stroke", "ok", verdict("tab.new", "ctrl+t"));
    Check("shortcut taken by another command", "inuse:tab.new", verdict("tab.close", "ctrl+t"));
    Check("shortcut taken, message names the command", "Ctrl+T is already used by New Tab.",
          se::CheckShortcut(keys, "tab.close", "ctrl+t").message);
    Check("shortcut without a modifier", "nomod", verdict("tab.new", "j"));
    Check("shortcut shift only", "nomod", verdict("tab.new", "shift+j"));
    Check("shortcut function key alone", "ok", verdict("tab.new", "f9"));
    Check("shortcut Super key", "super", verdict("tab.new", "cmd+j"));
    Check("shortcut Escape", "reserved", verdict("tab.new", "escape"));
    Check("shortcut Ctrl+Escape", "reserved", verdict("tab.new", "ctrl+escape"));
    Check("shortcut copy", "reserved", verdict("tab.new", "ctrl+c"));
    Check("shortcut paste", "reserved", verdict("tab.new", "ctrl+v"));
    Check("shortcut select all", "reserved", verdict("tab.new", "ctrl+a"));
    Check("shortcut Alt+F4", "reserved", verdict("tab.new", "alt+f4"));
    Check("shortcut Ctrl+Tab for another command", "reserved", verdict("tab.new", "ctrl+tab"));
    Check("shortcut Ctrl+Tab for the cycle command", "ok", verdict("tab.cycleNext", "ctrl+tab"));
    Check("shortcut a chord", "bad", verdict("tab.new", "ctrl+k ctrl+t"));
    Check("shortcut unknown key", "bad", verdict("tab.new", "ctrl+f13"));
    Check("shortcut the plus key", "bad", verdict("tab.new", "ctrl++"));
    Check("shortcut unknown command", "unknown", verdict("tab.explode", "ctrl+j"));
    // Editing keybindings.json: set, reset, customized, strokes.
    const std::string set = keys.SetShortcut(std::string("ctrl+shift+j"), "tab.new", birch::core::Keybindings::kEmptyUserFile);
    Json user;
    birch::core::ParseJson(set, &user);
    Check("set writes the new stroke", "tab.new", user.value("ctrl+shift+j", ""));
    Check("set switches the old default off", "null", user.contains("ctrl+t") && user["ctrl+t"].is_null() ? "null" : "x");
    birch::core::Keybindings changed(birch::core::Keybindings::PcDefaults());
    changed.Reload(set);
    Check("changed table has the new stroke", "tab.new", changed.CommandOnStroke("ctrl+shift+j").value_or(""));
    Check("changed table lost the old stroke", "none", changed.CommandOnStroke("ctrl+t").value_or("none"));
    Check("customized after a set", "yes", keys.Customized("tab.new", set) ? "yes" : "no");
    Check("another command is not customized", "no", keys.Customized("tab.close", set) ? "yes" : "no");
    Check("strokes of a changed command", "ctrl+shift+j", changed.StrokesFor("tab.new").empty() ? "" : changed.StrokesFor("tab.new")[0]);
    const std::string reset = keys.ResetShortcut("tab.new", set);
    Check("reset writes an empty file", "{}", [&] { Json j; birch::core::ParseJson(reset, &j); return j.dump(); }());
    changed.Reload(reset);
    Check("reset brings the default back", "tab.new", changed.CommandOnStroke("ctrl+t").value_or(""));
    Check("reset leaves other entries", "tab.close",
          [&] {
            const std::string two = keys.SetShortcut(std::string("ctrl+shift+k"), "tab.close", set);
            const std::string r = keys.ResetShortcut("tab.new", two);
            Json j;
            birch::core::ParseJson(r, &j);
            return j.value("ctrl+shift+k", "");
          }());
    const std::string removed = keys.SetShortcut(std::nullopt, "tab.new", birch::core::Keybindings::kEmptyUserFile);
    birch::core::Keybindings none(birch::core::Keybindings::PcDefaults());
    none.Reload(removed);
    Check("removing leaves the command without a shortcut", "0", std::to_string(none.StrokesFor("tab.new").size()));
    // The state the page is sent.
    se::SettingsView view;
    view.shortcuts.push_back({"tab.new", "New Tab", {"ctrl+t"}, "Ctrl+T", false});
    view.settings.blockingDisabledSites = {"a.example"};
    Json state;
    birch::core::ParseJson(se::SettingsStateJson(view), &state);
    Check("state holds the https-first value", "true", state["values"]["httpsFirst"].dump());
    Check("state holds the blocked list", "[\"a.example\"]", state["blocked"].dump());
    Check("state holds the shortcut", "Ctrl+T", state["shortcuts"][0]["shown"].get<std::string>());
    Check("state holds the search engine", "DuckDuckGo", state["values"]["searchEngineName"].get<std::string>());
  }
  Check("surround colour", "#F9DFAF", uc::SurroundColor({"#FFAA00"}, false));
  Check("surround colour (private)", "#26232E", uc::SurroundColor({}, true));
  Check("JSON quote", "\"a\\\"b\\\\c\"", uc::JsonQuote("a\"b\\c"));

  // Copy Link (tab.copyurl) and browser-side clipboard readiness (clipboard.ready).
  for (const char* name : {"tab.copyurl", "clipboard.ready"}) {
    Check(std::string(name) + " empty", "accepted", Verdict(name, "{}"));
    Check(std::string(name) + " with url", "refused", Verdict(name, "{\"url\":\"https://x.example/\"}"));
    Check(std::string(name) + " with id", "refused", Verdict(name, "{\"id\":" + id + "}"));
    Check(std::string(name) + " with path", "refused", Verdict(name, "{\"path\":\"/etc/passwd\"}"));
    Check(std::string(name) + " with script", "refused", Verdict(name, "{\"script\":\"alert(1)\"}"));
    Check(std::string(name) + " with extra arg", "refused", Verdict(name, "{\"x\":1}"));
  }
  {
    uc::SidebarState s;
    s.address = birch::core::AddressBoxFor(std::string("https://example.com/a"));
    s.full_url = "https://example.com/a";
    s.copy_shortcut = "Ctrl+Shift+C";
    s.selected_can_split = true;
    birch::core::SidebarRow r;
    r.kind = birch::core::SidebarRow::Kind::kSplit;
    r.item_id = "0F8FAD5B-D9CB-469F-A165-70867728950E";
    r.target_id = "11111111-1111-4111-8111-111111111111";
    r.pinned = true;
    r.loaded = true;
    r.on_screen = true;
    r.stacked = true;
    r.pane_titles = {"One", "Two"};
    s.rows.push_back(r);
    Json j;
    birch::core::ParseJson(uc::SidebarStateJson(s), &j);
    Check("SidebarStateJson includes canCopy", "true", j["address"]["canCopy"].dump());
    Check("SidebarStateJson includes copyShortcut", "Ctrl+Shift+C",
          j["address"]["copyShortcut"].get<std::string>());
    Check("SidebarStateJson includes selectedCanSplit", "true", j["selectedCanSplit"].dump());
    Check("SidebarStateJson includes row pinned", "true", j["rows"][0]["pinned"].dump());
    Check("SidebarStateJson includes row stacked", "true", j["rows"][0]["stacked"].dump());
    Check("SidebarStateJson includes row paneTitles", "[\"One\",\"Two\"]",
          j["rows"][0]["paneTitles"].dump());
  }

  // Row-menu sidebar.action validation (bad UUID, unknown action, extra args).
  auto side_msg = [&](const std::string& act, const std::string& aid,
                      const std::string& target = "", const std::string& text = "",
                      const std::string& extra = "", int index = 0, double value = 0) {
    return std::string("{\"action\":\"") + act + "\",\"id\":" + aid +
           ",\"target\":" + (target.empty() ? "\"\"" : target) +
           ",\"text\":\"" + text + "\",\"extra\":\"" + extra +
           "\",\"index\":" + std::to_string(index) + ",\"value\":" +
           std::to_string(value) + "}";
  };
  const std::string tid = "\"11111111-1111-4111-8111-111111111111\"";
  for (const char* act : {"tab.pin", "tab.favorite", "tab.duplicate", "tab.copyURL",
                          "tab.sleep", "tab.sleepOthers", "tab.closeUnpin",
                          "tab.backToPinned", "tab.pinHere",
                          "split.separate", "split.stacked", "split.swap",
                          "split.rotate", "split.pin"}) {
    Check(std::string("sidebar.action ") + act + " accepted", "accepted",
          Verdict("sidebar.action", side_msg(act, id)));
    Check(std::string("sidebar.action ") + act + " bad uuid", "refused",
          Verdict("sidebar.action", side_msg(act, "\"not-a-uuid\"")));
    Check(std::string("sidebar.action ") + act + " extra text", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "x")));
    Check(std::string("sidebar.action ") + act + " extra target", "refused",
          Verdict("sidebar.action", side_msg(act, id, tid)));
    Check(std::string("sidebar.action ") + act + " extra index", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "", 1)));
    Check(std::string("sidebar.action ") + act + " extra value", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "", 0, 1)));
  }
  for (const char* act : {"tab.moveToSpace", "split.moveToSpace", "split.removeTab"}) {
    Check(std::string("sidebar.action ") + act + " accepted", "accepted",
          Verdict("sidebar.action", side_msg(act, id, tid)));
    Check(std::string("sidebar.action ") + act + " missing target", "refused",
          Verdict("sidebar.action", side_msg(act, id)));
    Check(std::string("sidebar.action ") + act + " bad target", "refused",
          Verdict("sidebar.action", side_msg(act, id, "\"bad\"")));
    Check(std::string("sidebar.action ") + act + " extra extra", "refused",
          Verdict("sidebar.action", side_msg(act, id, tid, "", "x")));
  }
  Check("sidebar.action split.open stacked=1", "accepted",
        Verdict("sidebar.action", side_msg("split.open", id, "", "", "", 0, 1)));
  Check("sidebar.action split.open with target", "accepted",
        Verdict("sidebar.action", side_msg("split.open", id, tid, "", "", 0, 0)));
  Check("sidebar.action split.open bad target", "refused",
        Verdict("sidebar.action", side_msg("split.open", id, "\"bad\"", "", "", 0, 0)));
  Check("sidebar.action split.open bad value", "refused",
        Verdict("sidebar.action", side_msg("split.open", id, "", "", "", 0, 2)));
  Check("sidebar.action unknown tab action", "refused",
        Verdict("sidebar.action", side_msg("tab.eval", id)));

  for (const std::string act : {"space.delete", "space.sleep", "space.logins"}) {
    Check(act + " accepts a Space UUID", "accepted",
          Verdict("sidebar.action", side_msg(act, id)));
    Check(act + " requires a UUID", "refused",
          Verdict("sidebar.action", side_msg(act, "\"not-an-id\"")));
    Check(act + " refuses a target", "refused",
          Verdict("sidebar.action", side_msg(act, id, tid)));
    Check(act + " refuses text", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "name")));
    Check(act + " refuses extra", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "extra")));
    Check(act + " refuses an index", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "", 1)));
    Check(act + " checks whether value 1 is allowed",
          act == "space.logins" ? "accepted" : "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "", 0, 1)));
    Check(act + " refuses fractional values", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "", 0, 0.5)));
  }
  const auto space_action = Parse("sidebar.action",
      side_msg("space.delete", "\"abcdef12-abcd-4abc-8abc-abcdef123456\""));
  Check("Space action canonicalizes the id", "ABCDEF12-ABCD-4ABC-8ABC-ABCDEF123456",
        space_action.message ? space_action.message->id : "");

  // Rename and folder context menu sidebar.action schemas.
  Check("sidebar.action item.rename accepted", "accepted",
        Verdict("sidebar.action", side_msg("item.rename", id, "", "My Tab")));
  Check("sidebar.action item.rename empty text accepted", "accepted",
        Verdict("sidebar.action", side_msg("item.rename", id, "", "")));
  Check("sidebar.action item.rename 96 ASCII chars accepted", "accepted",
        Verdict("sidebar.action", side_msg("item.rename", id, "", std::string(96, 'a'))));
  {
    std::string utf8_96;
    for (int i = 0; i < 96; ++i) utf8_96 += "\xC3\xA9";  // 96 'é' chars (192 bytes)
    Check("sidebar.action item.rename 96 UTF-8 chars accepted", "accepted",
          Verdict("sidebar.action", side_msg("item.rename", id, "", utf8_96)));
    utf8_96 += "\xC3\xA9";
    Check("sidebar.action item.rename 97 UTF-8 chars refused", "refused",
          Verdict("sidebar.action", side_msg("item.rename", id, "", utf8_96)));
  }
  Check("sidebar.action item.rename 97 ASCII chars refused", "refused",
        Verdict("sidebar.action", side_msg("item.rename", id, "", std::string(97, 'a'))));
  Check("sidebar.action item.rename control char refused", "refused",
        Verdict("sidebar.action", side_msg("item.rename", id, "", "bad\\nname")));
  Check("sidebar.action item.rename bad uuid refused", "refused",
        Verdict("sidebar.action", side_msg("item.rename", "\"not-a-uuid\"", "", "Ok")));
  Check("sidebar.action item.rename extra target refused", "refused",
        Verdict("sidebar.action", side_msg("item.rename", id, tid, "Ok")));
  Check("sidebar.action item.rename extra extra refused", "refused",
        Verdict("sidebar.action", side_msg("item.rename", id, "", "Ok", "x")));
  Check("sidebar.action item.rename extra index refused", "refused",
        Verdict("sidebar.action", side_msg("item.rename", id, "", "Ok", "", 1)));
  Check("sidebar.action item.rename extra value refused", "refused",
        Verdict("sidebar.action", side_msg("item.rename", id, "", "Ok", "", 0, 1)));
  for (const char* act : {"folder.ungroup", "folder.createInside"}) {
    Check(std::string("sidebar.action ") + act + " accepted", "accepted",
          Verdict("sidebar.action", side_msg(act, id)));
    Check(std::string("sidebar.action ") + act + " bad uuid refused", "refused",
          Verdict("sidebar.action", side_msg(act, "\"bad\"")));
    Check(std::string("sidebar.action ") + act + " extra target refused", "refused",
          Verdict("sidebar.action", side_msg(act, id, tid)));
    Check(std::string("sidebar.action ") + act + " extra text refused", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "x")));
    Check(std::string("sidebar.action ") + act + " extra extra refused", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "x")));
    Check(std::string("sidebar.action ") + act + " extra index refused", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "", 1)));
    Check(std::string("sidebar.action ") + act + " extra value refused", "refused",
          Verdict("sidebar.action", side_msg(act, id, "", "", "", 0, 1)));
  }


  // The site panel and blocked pop-ups (owner-approved 2026-12-06).
  {
    const std::string pid = "\"0f8fad5b-d9cb-469f-a165-70867728950e\"";
    Check("sitepanel.open takes nothing", "accepted", Verdict("sitepanel.open", "{}"));
    Check("sitepanel.open refuses a tab id", "refused", Verdict("sitepanel.open", "{\"id\":" + pid + "}"));
    Check("sitepanel.open refuses an address", "refused", Verdict("sitepanel.open", "{\"url\":\"https://a.example/\"}"));
    uc::ParseResult o = Parse("popup.open", "{\"id\":" + pid + "}");
    Check("popup.open keeps the row id", "0F8FAD5B-D9CB-469F-A165-70867728950E",
          o.message ? o.message->id : "refused");
    Check("popup.open without an id", "refused", Verdict("popup.open", "{}"));
    Check("popup.open with an address instead of an id", "refused",
          Verdict("popup.open", "{\"id\":\"https://a.example/\"}"));
    Check("popup.open with a host", "refused", Verdict("popup.open", "{\"id\":\"example.com\"}"));
    Check("popup.open with an extra url", "refused",
          Verdict("popup.open", "{\"id\":" + pid + ",\"url\":\"https://a.example/\"}"));
    Check("popup.openall takes nothing", "accepted", Verdict("popup.openall", "{}"));
    Check("popup.openall refuses an id", "refused", Verdict("popup.openall", "{\"id\":" + pid + "}"));
    uc::ParseResult a = Parse("popup.allowsite", "{\"site\":\"example.com\"}");
    Check("popup.allowsite keeps the site", "example.com", a.message ? a.message->text : "refused");
    Check("popup.allowsite refuses an address", "refused",
          Verdict("popup.allowsite", "{\"site\":\"https://example.com/\"}"));
    Check("popup.allowsite refuses a path", "refused", Verdict("popup.allowsite", "{\"site\":\"/etc/passwd\"}"));
    Check("popup.allowsite refuses uppercase", "refused", Verdict("popup.allowsite", "{\"site\":\"Example.com\"}"));
    Check("popup.allowsite refuses a script", "refused", Verdict("popup.allowsite", "{\"site\":\"alert(1)\"}"));
    Check("popup.allowsite without a site", "refused", Verdict("popup.allowsite", "{}"));
    Check("popup.allowsite site as a number", "refused", Verdict("popup.allowsite", "{\"site\":5}"));
    Check("popup.allowsite extra key", "refused",
          Verdict("popup.allowsite", "{\"site\":\"example.com\",\"x\":1}"));
    uc::ParseResult sw = Parse("popup.setsite", "{\"site\":\"example.com\",\"allowed\":true}");
    Check("popup.setsite keeps site and switch", "example.com|true",
          sw.message ? sw.message->text + "|" + (sw.message->enabled ? "true" : "false") : "refused");
    Check("popup.setsite off", "false",
          Parse("popup.setsite", "{\"site\":\"example.com\",\"allowed\":false}").message->enabled ? "true" : "false");
    Check("popup.setsite allowed as text", "refused",
          Verdict("popup.setsite", "{\"site\":\"example.com\",\"allowed\":\"yes\"}"));
    Check("popup.setsite without allowed", "refused", Verdict("popup.setsite", "{\"site\":\"example.com\"}"));
    Check("popup.setsite with an address", "refused",
          Verdict("popup.setsite", "{\"site\":\"https://example.com\",\"allowed\":true}"));
    Check("popup.setsite extra key", "refused",
          Verdict("popup.setsite", "{\"site\":\"example.com\",\"allowed\":true,\"id\":" + pid + "}"));
    // Settings ▸ Websites "Pop-ups allowed on" uses the existing list messages.
    for (const char* name : {"settings.list.add", "settings.list.remove"}) {
      Check(std::string(name) + " popupAllowedSites", "accepted",
            Verdict(name, "{\"list\":\"popupAllowedSites\",\"site\":\"example.com\"}"));
    }
    Check("popupAllowedSites is a list setting", "yes",
          birch::core::settings_edit::IsListSetting("popupAllowedSites") ? "yes" : "no");
    {
      birch::core::Settings st;
      const bool added = birch::core::settings_edit::ListAdd(&st, "popupAllowedSites", "example.com");
      const bool twice = birch::core::settings_edit::ListAdd(&st, "popupAllowedSites", "example.com");
      Check("ListAdd popupAllowedSites once", "1|1|1", std::string(added ? "1" : "0") + "|" + (twice ? "1" : "0") +
                                                           "|" + std::to_string(st.popupAllowedSites.size()));
      const bool removed = birch::core::settings_edit::ListRemove(&st, "popupAllowedSites", "example.com");
      Check("ListRemove popupAllowedSites", "1|0", std::string(removed ? "1" : "0") + "|" +
                                                     std::to_string(st.popupAllowedSites.size()));
    }
    // Numeric addresses keep per-site choices apart (SiteKey makes both "0.1").
    {
      auto key = [](const char* h) { return birch::core::SiteSettingsKey(std::string(h)).value_or("none"); };
      auto in = [](const char* h, const char* entry) {
        return std::string(birch::core::SiteHostIsIn(std::string(h), {entry}) ? "yes" : "no");
      };
      Check("settings key of a numeric address", "192.168.0.1", key("192.168.0.1"));
      Check("settings key of a name", "example.com", key("www.example.com"));
      Check("settings key of a name with numbers", "0.example", key("192.168.0.example"));
      Check("a numeric address matches itself", "yes", in("192.168.0.1", "192.168.0.1"));
      Check("another numeric address doesn't", "no", in("10.0.0.1", "192.168.0.1"));
      Check("an old shortened entry matches no address", "no|no", in("10.0.0.1", "0.1") + "|" + in("192.168.0.1", "0.1"));
      // Forget This Site: one numeric address leaves another alone.
      Check("forget key of a numeric address", "192.168.0.1|192.168.0.1",
            birch::core::SiteKeyOf("http://192.168.0.1:8080/x") + "|" + birch::core::SiteKeyOf("192.168.0.1"));
      Check("forget key of an IPv6 address: page, cookie domain, bare", "2001:db8::1|2001:db8::1|2001:db8::1",
            birch::core::SiteKeyOf("http://[2001:db8::1]:8080/x") + "|" + birch::core::SiteKeyOf("[2001:db8::1]") + "|" +
                birch::core::SiteKeyOf("2001:db8::1"));
      Check("forget key of an IPv6 address ending in an IPv4 one", "::ffff:192.168.0.1",
            birch::core::SiteKeyOf("http://[::ffff:192.168.0.1]/"));
      for (const char* good : {"::1", "::", "2001:db8::1", "fe80::", "1:2:3:4:5:6:7:8", "::ffff:c0a8:1"}) {
        Check(std::string("IPv6 key ") + good, "yes", birch::core::IsIpv6Key(good) ? "yes" : "no");
      }
      for (const char* bad : {"", ":", "1", "a:b", ":::", "1::2::3", ":1:2:3:4:5:6:7", "1:2:3:4:5:6:7:", "1:2:3:4:5:6:7:8:9",
                              "1:2:3:4::5:6:7:8", "12345::", "[::1]", "::G", "::FF", "::1/x", "::1%en0", "example.com:80"}) {
        Check(std::string("not an IPv6 key: ") + bad, "no", birch::core::IsIpv6Key(bad) ? "yes" : "no");
      }
      Check("a host with a port is not IPv6", "example.com", birch::core::SiteKeyOf("a.example.com:8080"));
      Check("forget key of a name", "example.com", birch::core::SiteKeyOf("https://www.a.example.com/x"));
      birch::core::History history;
      history.Record("http://192.168.0.1/", "one", 1000);
      history.Record("http://10.0.0.1/", "two", 1000);
      const size_t pages = history.RemoveSite("192.168.0.1");
      Check("forgetting a numeric address removes its history only", "1|kept",
            std::to_string(pages) + "|" +
                (history.Find("http://10.0.0.1/") ? "kept" : "gone"));
      std::vector<birch::core::ArchivedTab> tabs(2);
      tabs[0].url = "http://192.168.0.1/";
      tabs[1].url = "http://10.0.0.1/";
      const size_t archived = birch::core::RemoveArchivedTabs(&tabs, 0, "192.168.0.1");
      Check("and its archived tabs only", "1|http://10.0.0.1/",
            std::to_string(archived) + "|" +
                (tabs.empty() ? std::string() : tabs[0].url));
      Check("names still cover subdomains", "yes", in("a.example.com", "example.com"));
    }
    // The facts the app sends.
    namespace sp = birch::core::site_panel;
    Check("button none off the web", "none", sp::ButtonState(false, 3, true));
    Check("button quiet on a plain page", "quiet", sp::ButtonState(true, 0, false));
    Check("button blocked wins", "blocked", sp::ButtonState(true, 2, true));
    Check("button location", "location", sp::ButtonState(true, 0, true));
    Check("popup label drops scheme and query", "ads.example.net/open",
          sp::PopupLabel("https://ads.example.net/open?x=1#y"));
    Check("popup label shortens", "yes", sp::PopupLabel("https://a.example/" + std::string(200, 'p')).size() <= 84 ? "yes" : "no");
    birch::core::Json j;
    bool ok = birch::core::ParseJson(sp::ButtonJson("T", "blocked", 2, "a\"b</script>"), &j);
    Check("button JSON keeps hostile text as text", "yes",
          ok && j["state"] == "blocked" && j["count"] == 2 && j["site"] == "a\"b</script>" ? "yes" : "no");
    sp::State st;
    st.tab_id = "T";
    st.site = "example.com";
    st.shown = "example.com";
    st.popups.push_back({"I1", "x.example/a"});
    st.blocked = 3;
    st.allowed = true;
    st.can_save = false;
    st.location = "denied";
    ok = birch::core::ParseJson(sp::PanelJson(st), &j);
    Check("panel JSON", "yes",
          ok && j["blocked"] == 3 && j["popups"].size() == 1 && j["popups"][0]["label"] == "x.example/a" &&
                  j["allowed"] == true && j["canSave"] == false && j["location"] == "denied" && j["auto"] == false
              ? "yes" : "no");
    st.location = "allowed";
    ok = birch::core::ParseJson(sp::PanelJson(st), &j);
    Check("panel JSON says allowed", "allowed", ok ? j["location"].get<std::string>() : "");
    st.location = "unavailable";
    ok = birch::core::ParseJson(sp::PanelJson(st), &j);
    Check("panel JSON says unavailable", "unavailable", ok ? j["location"].get<std::string>() : "");
    st.location = "<script>";
    ok = birch::core::ParseJson(sp::PanelJson(st), &j);
    Check("panel JSON never carries another location word", "none", ok ? j["location"].get<std::string>() : "");
  }

  std::printf("ui-channel: summary checks=%d failed=%d\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
