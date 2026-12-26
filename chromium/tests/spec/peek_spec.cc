#include "tests/spec/peek_spec.h"

#include "core/peek.h"

namespace birch::core::spec {

namespace {

peek::Input Read(const Json& in) {
  peek::Input input;
  input.link = in["link"].get<std::string>();
  const std::string nav = in["navigation"].get<std::string>();
  input.navigation = nav == "link click"          ? peek::Navigation::kLinkClick
                     : nav == "typed or redirect" ? peek::Navigation::kTypedOrRedirect
                     : nav == "form submit"       ? peek::Navigation::kFormSubmit
                                                  : peek::Navigation::kScript;
  if (!in["modifier"].is_null()) {
    const std::string m = in["modifier"].get<std::string>();
    input.modifier = m == "shift"    ? peek::Modifier::kShift
                     : m == "middle" ? peek::Modifier::kMiddle
                                     : peek::Modifier::kCommand;
  }
  input.page_is_a_tab = in["page_is_a_tab"].get<bool>();
  if (!in["page_url"].is_null()) input.page_url = in["page_url"].get<std::string>();
  if (!in["pinnedURL"].is_null()) input.pinned_url = in["pinnedURL"].get<std::string>();
  const std::string where = in["tab_location"].get<std::string>();
  input.pinned_or_favorite = where == "pinned" || where == "favorite";
  input.peek_links_from_all_tabs = in["peekLinksFromAllTabs"].get<bool>();
  input.peek_links_from_pinned_tabs = in["peekLinksFromPinnedTabs"].get<bool>();
  for (const Json& site : in["peekExcludedSites"]) {
    input.excluded_sites.push_back(site.get<std::string>());
  }
  input.search_engine_url = in["searchEngineURL"].get<std::string>();
  return input;
}

void Add(std::vector<CaseOut>* out, const std::string& name, Json expected, Json got) {
  CaseOut c;
  c.name = name;
  c.expected = std::move(expected);
  c.got = std::move(got);
  out->push_back(std::move(c));
}

}  // namespace

std::vector<CaseOut> RunPeek(const Json& doc) {
  std::vector<CaseOut> out;
  for (const Json& cs : doc["cases"]) {
    peek::Input input = Read(cs["input"]);
    Add(&out, cs["name"].get<std::string>(), cs["expected"],
        Json{{"outcome", peek::OutcomeName(peek::Decide(input))}});
  }
  // Extras: a Peek page (not a tab) never previews its own links, and the
  // excluded list is trimmed and case-insensitive; chrome-extension pages
  // are not "another app".
  peek::Input base;
  base.link = "https://b.example/x";
  base.page_url = "https://a.example/";
  base.search_engine_url = "https://duckduckgo.com/?q=%s";
  auto outcome = [](const peek::Input& i) { return std::string(peek::OutcomeName(peek::Decide(i))); };
  Add(&out, "extra: other site previews with the defaults' empty list", "peek", outcome(base));
  peek::Input in = base;
  in.page_is_a_tab = false;
  Add(&out, "extra: a Peek or mini page navigates in place", "navigate", outcome(in));
  in = base;
  in.page_is_a_tab = false;
  in.modifier = peek::Modifier::kShift;
  Add(&out, "extra: shift-click inside a Peek page stays in it", "navigate", outcome(in));
  in = base;
  in.excluded_sites = {"  A.Example "};
  Add(&out, "extra: excluded entries are trimmed and case-insensitive", "navigate", outcome(in));
  in = base;
  in.link = "chrome-extension://abcdefghijklmnopabcdefghijklmnop/dashboard.html";
  Add(&out, "extra: an extension page is not another app and not a preview", "navigate", outcome(in));
  in = base;
  in.link = "HTTPS://B.EXAMPLE/x";
  Add(&out, "extra: scheme case is ignored", "peek", outcome(in));
  in = base;
  in.link = "tel:123";
  Add(&out, "extra: tel: asks for another app", "ask to open another app", outcome(in));
  in = base;
  in.link = "sms:123";
  in.modifier = peek::Modifier::kCommand;
  Add(&out, "extra: an app scheme asks even with a modifier", "ask to open another app", outcome(in));
  // Links other apps hand Aureo on the command line.
  auto launch = [](const std::string& a) {
    auto link = peek::LaunchLink(a);
    return link ? *link : std::string("<ignored>");
  };
  Add(&out, "extra: https argument opens", "https://b.example/x?y=1#z", launch("https://b.example/x?y=1#z"));
  Add(&out, "extra: http argument opens", "http://b.example/", launch("http://b.example/"));
  Add(&out, "extra: scheme case ignored", "HTTPS://B.EXAMPLE/", launch("HTTPS://B.EXAMPLE/"));
  for (const char* bad : {"", "file:///etc/passwd", "javascript:alert(1)", "data:text/html,x",
                          "aureo://welcome/", "chrome-extension://a/b.html", "mailto:a@b.example",
                          "/home/x/page.html", "https://", "https:///nohost",
                          "https://a.example/ x", "https://a.example/\n", "--flag", "about:blank"}) {
    Add(&out, std::string("extra: launch argument ignored: ") + bad, "<ignored>", launch(bad));
  }
  // Local web pages from the file manager.
  auto target = [](const std::string& a) {
    auto link = peek::LaunchTarget(a);
    return link ? *link : std::string("<ignored>");
  };
  for (const char* good : {"file:///home/x/my%20page.html", "file:///home/x/a.HTM",
                           "file:///home/x/a.xhtml", "file:///home/x/a.html?b#c", "https://b.example/"}) {
    Add(&out, std::string("extra: opened from outside: ") + good, good, target(good));
  }
  Add(&out, "extra: this computer by name", "file:///home/x/a.html",
      target("file://localhost/home/x/a.html"));
  for (const char* bad : {"file:///etc/passwd", "file:///etc/passwd?.html", "file:///etc/passwd#a.html",
                          "file:///etc/passwd%00.html", "file://server/share/a.html",
                          "file:////server/share/a.html", "file:///home/x/a.html/", "file:///home/x/.html",
                          "file:///home/x/a.txt", "file:a.html", "file:///home/x/a b.html",
                          "file:///\\server\\a.html", "/home/x/a.html", "javascript:a.html",
                          "chrome-extension://a/b.html"}) {
    Add(&out, std::string("extra: ignored from outside: ") + bad, "<ignored>", target(bad));
  }
  Add(&out, "extra: over-long argument ignored", "<ignored>",
      launch("https://a.example/" + std::string(5000, 'a')));
  return out;
}

}  // namespace birch::core::spec
