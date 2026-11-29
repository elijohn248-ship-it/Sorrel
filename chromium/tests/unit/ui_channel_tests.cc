// core/ui_channel against hand-written good and bad messages (no CEF). The
// app-level checks (who may send, process separation, navigation) are the
// BIRCH_TEST=channel scenario in tests/hooks/channel_hooks.cc.
//   birch_ui_channel_tests   -> "ui-channel: <what> expected=… got=… -> PASS|FAIL"
#include <cstdio>
#include <string>

#include "core/asks.h"
#include "core/extension_id.h"
#include "core/json.h"
#include "core/ui_channel.h"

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
  Check("names listed", "48", std::to_string(uc::Names().size()));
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
    ak::Request rq;
    rq.id = "x";
    rq.kind = ak::Kind::kDialog;
    rq.message = "</script><img src=x onerror=alert(1)>";
    Json j;
    bool parsed = birch::core::ParseJson(ak::RequestJson(rq), &j);
    Check("card JSON keeps hostile text as text", "yes",
          parsed && j["message"] == rq.message && j["kind"] == "dialog" ? "yes" : "no");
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
  Check("surround colour", "#F9DFAF", uc::SurroundColor({"#FFAA00"}, false));
  Check("surround colour (private)", "#26232E", uc::SurroundColor({}, true));
  Check("JSON quote", "\"a\\\"b\\\\c\"", uc::JsonQuote("a\"b\\c"));

  std::printf("ui-channel: summary checks=%d failed=%d\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
