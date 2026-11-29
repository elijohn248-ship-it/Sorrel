#include "core/import.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/codec.h"
#include "core/json.h"
#include "core/site.h"
#include "core/store.h"
#include "core/theme.h"

namespace birch::core::importer {

namespace {

constexpr int kHardDepth = 64;  // a walk over untrusted nesting never goes deeper

// ---- UTF-8 and text ------------------------------------------------------------------------

bool IsControl(unsigned char c) { return c < 0x20 || c == 0x7F; }

void AppendUtf8(uint32_t cp, std::string* out) {
  if (cp < 0x80) {
    out->push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

std::string Lower(const std::string& s) { return ToLowerAscii(s); }

bool EqualNoCase(const std::string& a, const std::string& b) {
  return Lower(TrimSpaces(a)) == Lower(TrimSpaces(b));
}

const Json* Get(const Json& obj, const char* key) {
  if (!obj.is_object()) return nullptr;
  auto it = obj.find(key);
  return it == obj.end() ? nullptr : &*it;
}

std::string StringOf(const Json* j) {
  return j && j->is_string() ? j->get<std::string>() : std::string();
}

// What a walk over one file keeps count of.
struct Budget {
  ParseStats* stats;
  bool Full() const { return stats->items >= kMaxItems; }
};

// A tab node when |url| is a plain http(s) address and the budget allows.
bool AddTab(Budget* budget, const std::string& title, const std::string& url,
            std::vector<Node>* out) {
  if (budget->Full()) {
    budget->stats->truncated = true;
    return false;
  }
  std::optional<std::string> clean = CleanUrl(url);
  if (!clean) {
    budget->stats->rejected++;
    return false;
  }
  Node n;
  n.kind = Node::Kind::kTab;
  n.title = CleanTitle(title);
  n.url = *clean;
  out->push_back(std::move(n));
  budget->stats->items++;
  return true;
}

// ---- Chromium Bookmarks JSON -----------------------------------------------------------------

void WalkChromium(const Json& list, int depth, Budget* budget, std::vector<Node>* out) {
  if (!list.is_array() || depth > kHardDepth) return;
  for (const Json& child : list) {
    if (!child.is_object()) continue;
    const std::string type = StringOf(Get(child, "type"));
    if (type == "url") {
      AddTab(budget, StringOf(Get(child, "name")), StringOf(Get(child, "url")), out);
    } else if (type == "folder") {
      const Json* children = Get(child, "children");
      if (!children) continue;
      if (depth >= kMaxTreeDepth) {  // too deep: its pages join the parent
        WalkChromium(*children, depth + 1, budget, out);
        continue;
      }
      Node folder;
      folder.kind = Node::Kind::kFolder;
      folder.title = CleanTitle(StringOf(Get(child, "name")));
      WalkChromium(*children, depth + 1, budget, &folder.children);
      if (!folder.children.empty()) out->push_back(std::move(folder));
    }
    if (budget->Full()) {
      budget->stats->truncated = true;
      return;
    }
  }
}

// ---- Netscape bookmarks HTML ---------------------------------------------------------------

constexpr size_t kTagWindow = 65536;     // a tag longer than this is not a tag
constexpr size_t kContentWindow = 8192;  // an <a>/<h3> longer than this is dropped

size_t FindNoCase(const std::string& text, const char* needle, size_t from, size_t limit) {
  const size_t n = std::char_traits<char>::length(needle);
  const size_t end = std::min(text.size(), limit);
  if (end < n) return std::string::npos;
  for (size_t i = from; i + n <= end; ++i) {
    size_t j = 0;
    while (j < n) {
      char c = text[i + j];
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
      if (c != needle[j]) break;
      ++j;
    }
    if (j == n) return i;
  }
  return std::string::npos;
}

std::string DecodeEntities(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out.push_back(s[i]);
      continue;
    }
    const size_t semi = s.find(';', i + 1);
    if (semi == std::string::npos || semi - i > 10) {
      out.push_back('&');
      continue;
    }
    const std::string name = s.substr(i + 1, semi - i - 1);
    std::string rep;
    bool ok = true;
    if (name == "amp") rep = "&";
    else if (name == "lt") rep = "<";
    else if (name == "gt") rep = ">";
    else if (name == "quot") rep = "\"";
    else if (name == "apos") rep = "'";
    else if (name == "nbsp") rep = " ";
    else if (name.size() >= 2 && name[0] == '#') {
      const bool hex = name[1] == 'x' || name[1] == 'X';
      const size_t start = hex ? 2 : 1;
      uint32_t cp = 0;
      ok = name.size() > start;
      for (size_t k = start; ok && k < name.size(); ++k) {
        const char c = name[k];
        int d = (c >= '0' && c <= '9')   ? c - '0'
                : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10
                : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10
                                              : -1;
        if (d < 0) ok = false;
        else cp = cp * (hex ? 16 : 10) + static_cast<uint32_t>(d);
      }
      if (ok && (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))) ok = false;
      if (ok) AppendUtf8(cp, &rep);
    } else {
      ok = false;
    }
    if (!ok) {
      out.push_back('&');
      continue;
    }
    out += rep;
    i = semi;
  }
  return out;
}

std::string StripTags(const std::string& s) {
  std::string out;
  bool in_tag = false;
  for (char c : s) {
    if (c == '<') in_tag = true;
    else if (c == '>' && in_tag) in_tag = false;
    else if (!in_tag) out.push_back(c);
  }
  return out;
}

struct Attributes {
  std::string href;
  bool toolbar = false;
};

// The attributes of one tag (the text between the name and '>'); only the two
// that matter are kept.
Attributes ReadAttributes(const std::string& s) {
  Attributes a;
  size_t i = 0;
  for (int count = 0; i < s.size() && count < 64; ++count) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n' || s[i] == '/')) ++i;
    const size_t name_start = i;
    while (i < s.size() && s[i] != '=' && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' &&
           s[i] != '\n' && s[i] != '/' && s[i] != '>') {
      ++i;
    }
    if (i == name_start) {
      ++i;
      continue;
    }
    const std::string name = Lower(s.substr(name_start, i - name_start));
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    std::string value;
    if (i < s.size() && s[i] == '=') {
      ++i;
      while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
      if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
        const char q = s[i++];
        const size_t end = s.find(q, i);
        value = s.substr(i, end == std::string::npos ? std::string::npos : end - i);
        i = end == std::string::npos ? s.size() : end + 1;
      } else {
        const size_t vs = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') ++i;
        value = s.substr(vs, i - vs);
      }
    }
    if (name == "href") a.href = value;
    else if (name == "personal_toolbar_folder") a.toolbar = Lower(value) == "true";
  }
  return a;
}

}  // namespace

// ---- small checks ---------------------------------------------------------------------------

bool ValidUtf8(const std::string& s) {
  size_t i = 0;
  const size_t n = s.size();
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    int extra;
    uint32_t cp;
    if (c >= 0xC2 && c <= 0xDF) { extra = 1; cp = c & 0x1F; }
    else if (c >= 0xE0 && c <= 0xEF) { extra = 2; cp = c & 0x0F; }
    else if (c >= 0xF0 && c <= 0xF4) { extra = 3; cp = c & 0x07; }
    else return false;
    if (i + static_cast<size_t>(extra) >= n) return false;
    for (int k = 1; k <= extra; ++k) {
      const unsigned char d = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
      if ((d & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (d & 0x3F);
    }
    if (extra == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) return false;
    if (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return false;
    i += static_cast<size_t>(extra) + 1;
  }
  return true;
}

std::optional<std::string> CleanUrl(const std::string& url) {
  const std::string u = TrimSpaces(url);
  if (u.empty() || u.size() > kMaxUrlBytes) return std::nullopt;
  if (!StartsWithNoCase(u, "http://") && !StartsWithNoCase(u, "https://")) return std::nullopt;
  for (unsigned char c : u) {
    if (c <= 0x20 || c == 0x7F) return std::nullopt;  // spaces and control characters
  }
  if (!ValidUtf8(u)) return std::nullopt;
  const std::optional<std::string> host = UrlHost(u);
  if (!host || host->empty()) return std::nullopt;
  return u;
}

std::string CleanTitle(const std::string& title) {
  if (!ValidUtf8(title)) return std::string();
  std::string out;
  bool space = true;  // leading spaces dropped
  for (unsigned char c : title) {
    if (IsControl(c) || c == ' ') {
      if (!space) out.push_back(' ');
      space = true;
    } else {
      out.push_back(static_cast<char>(c));
      space = false;
    }
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  if (out.size() > kMaxTitleBytes) {
    size_t cut = kMaxTitleBytes;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
    out.resize(cut);
  }
  return out;
}

bool JsonDepthOk(const std::string& text, size_t limit) {
  size_t depth = 0;
  bool in_string = false, escape = false;
  for (char c : text) {
    if (in_string) {
      if (escape) escape = false;
      else if (c == '\\') escape = true;
      else if (c == '"') in_string = false;
      continue;
    }
    if (c == '"') in_string = true;
    else if (c == '{' || c == '[') {
      if (++depth > limit) return false;
    } else if ((c == '}' || c == ']') && depth > 0) {
      --depth;
    }
  }
  return true;
}

size_t CountTabs(const std::vector<Node>& nodes) {
  size_t n = 0;
  std::vector<const Node*> stack;
  for (const Node& node : nodes) stack.push_back(&node);
  while (!stack.empty()) {
    const Node* node = stack.back();
    stack.pop_back();
    if (node->kind == Node::Kind::kTab) ++n;
    for (const Node& c : node->children) stack.push_back(&c);
  }
  return n;
}

std::string CountsText(const Counts& c) {
  std::vector<std::string> parts;
  auto add = [&parts](int n, const char* one, const char* many) {
    if (n > 0) parts.push_back(std::to_string(n) + " " + (n == 1 ? one : many));
  };
  add(c.pinned, "pinned tab", "pinned tabs");
  add(c.folders, "folder", "folders");
  add(c.splits, "split view", "split views");
  add(c.tabs, "tab", "tabs");
  add(c.favorites, "favorite", "favorites");
  add(c.spaces, "space", "spaces");
  if (parts.empty()) return "Nothing new to import";
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) out += (i ? ", " : "") + parts[i];
  return out;
}

const std::vector<Source>& Sources() {
  static const std::vector<Source> list = {
      {"arc", "Arc", SourceKind::kArc, "\xF0\x9F\x8C\x88"},
      {"chrome", "Google Chrome", SourceKind::kChromium, "\xF0\x9F\x8C\x90"},
      {"chromium", "Chromium", SourceKind::kChromium, "\xF0\x9F\x8C\x90"},
      {"brave", "Brave", SourceKind::kChromium, "\xF0\x9F\xA6\x81"},
      {"edge", "Microsoft Edge", SourceKind::kChromium, "\xF0\x9F\x8C\x8A"},
      {"vivaldi", "Vivaldi", SourceKind::kChromium, "\xF0\x9F\x8E\xBB"},
      {"helium", "Helium", SourceKind::kChromium, "\xF0\x9F\x8E\x88"},
      {"html", "Imported Bookmarks", SourceKind::kHtml, "\xF0\x9F\x93\x91"},
  };
  return list;
}

const Source* FindSource(const std::string& id) {
  for (const Source& s : Sources()) {
    if (id == s.id) return &s;
  }
  return nullptr;
}

// ---- Chromium bookmarks ----------------------------------------------------------------------

bool ParseChromiumBookmarks(const std::string& text, std::vector<Node>* out,
                            ParseStats* stats, std::string* error) {
  ParseStats local;
  if (!stats) stats = &local;
  *stats = ParseStats();
  out->clear();
  if (text.size() > kMaxFileBytes) {
    *error = "The file is too large.";
    return false;
  }
  if (!JsonDepthOk(text)) {
    *error = "The file is nested too deeply to be a bookmarks file.";
    return false;
  }
  Json root;
  if (!ParseJson(text, &root) || !root.is_object()) {
    *error = "This is not a Chromium bookmarks file.";
    return false;
  }
  const Json* roots = Get(root, "roots");
  if (!roots || !roots->is_object()) {
    *error = "This is not a Chromium bookmarks file.";
    return false;
  }
  Budget budget{stats};
  const std::pair<const char*, const char*> kinds[] = {
      {"bookmark_bar", ""}, {"other", "Other bookmarks"}, {"synced", "Mobile bookmarks"}};
  for (const auto& [key, fallback] : kinds) {
    const Json* node = Get(*roots, key);
    if (!node || !node->is_object()) continue;
    const Json* children = Get(*node, "children");
    if (!children) continue;
    std::vector<Node> items;
    WalkChromium(*children, 1, &budget, &items);
    if (items.empty()) continue;
    if (std::string(fallback).empty()) {
      for (Node& n : items) out->push_back(std::move(n));  // the bar's pages sit at the top
    } else {
      Node folder;
      folder.kind = Node::Kind::kFolder;
      std::string name = CleanTitle(StringOf(Get(*node, "name")));
      folder.title = name.empty() ? fallback : name;
      folder.children = std::move(items);
      out->push_back(std::move(folder));
    }
  }
  return true;
}

// ---- bookmarks HTML ----------------------------------------------------------------------------

bool ParseBookmarksHtml(const std::string& text, std::vector<Node>* out, ParseStats* stats,
                        std::string* error) {
  ParseStats local;
  if (!stats) stats = &local;
  *stats = ParseStats();
  out->clear();
  if (text.size() > kMaxFileBytes) {
    *error = "The file is too large.";
    return false;
  }
  Budget budget{stats};
  Node root;
  root.kind = Node::Kind::kFolder;
  std::vector<Node*> stack{&root};
  Node* pending = nullptr;  // a folder whose <DL> has not come yet
  std::set<size_t> toolbar;  // indexes of top-level toolbar folders
  bool saw_list = false, saw_link = false;
  size_t folders = 0;
  size_t pos = 0;
  while (pos < text.size()) {
    const size_t lt = text.find('<', pos);
    if (lt == std::string::npos) break;
    if (text.compare(lt, 4, "<!--") == 0) {
      const size_t end = text.find("-->", lt + 4);
      pos = end == std::string::npos ? text.size() : end + 3;
      continue;
    }
    size_t i = lt + 1;
    const bool closing = i < text.size() && text[i] == '/';
    if (closing) ++i;
    const size_t name_start = i;
    while (i < text.size() && i - name_start < 16 &&
           ((text[i] >= 'a' && text[i] <= 'z') || (text[i] >= 'A' && text[i] <= 'Z') ||
            (text[i] >= '0' && text[i] <= '9'))) {
      ++i;
    }
    const std::string name = Lower(text.substr(name_start, i - name_start));
    if (name.empty()) {
      pos = lt + 1;
      continue;
    }
    // The end of the tag, skipping quoted attribute values.
    size_t gt = i;
    char quote = 0;
    const size_t limit = std::min(text.size(), lt + kTagWindow);
    for (; gt < limit; ++gt) {
      const char c = text[gt];
      if (quote) {
        if (c == quote) quote = 0;
      } else if (c == '"' || c == '\'') {
        quote = c;
      } else if (c == '>') {
        break;
      }
    }
    if (gt >= limit) {
      pos = lt + 1;  // no end to this tag: not a tag
      continue;
    }
    const std::string attr_text = text.substr(i, gt - i);
    pos = gt + 1;
    if (name == "dl") {
      saw_list = true;
      if (closing) {
        if (stack.size() > 1) stack.pop_back();
      } else if (pending && stack.size() < static_cast<size_t>(kMaxTreeDepth)) {
        stack.push_back(pending);
        pending = nullptr;
      } else {
        stack.push_back(stack.back());  // an unnamed (or too deep) level
        pending = nullptr;
      }
    } else if ((name == "h3" || name == "h1" || name == "h2") && !closing) {
      const size_t close = FindNoCase(text, ("</" + name).c_str(), pos, pos + kContentWindow);
      if (close == std::string::npos) {
        pos = std::min(text.size(), pos + kContentWindow);  // dropped; keeps the scan linear
        continue;
      }
      const std::string title = CleanTitle(DecodeEntities(StripTags(text.substr(pos, close - pos))));
      pos = close;
      if (name != "h3" || ++folders > kMaxItems) continue;  // page headings are not folders
      const Attributes a = ReadAttributes(attr_text);
      Node* parent = stack.back();
      Node folder;
      folder.kind = Node::Kind::kFolder;
      folder.title = title;
      parent->children.push_back(std::move(folder));
      pending = &parent->children.back();
      if (a.toolbar && parent == &root) toolbar.insert(parent->children.size() - 1);
    } else if (name == "a" && !closing) {
      const size_t close = FindNoCase(text, "</a", pos, pos + kContentWindow);
      if (close == std::string::npos) {
        pos = std::min(text.size(), pos + kContentWindow);
        continue;
      }
      const std::string title = DecodeEntities(StripTags(text.substr(pos, close - pos)));
      pos = close;
      const Attributes a = ReadAttributes(attr_text);
      pending = nullptr;
      saw_link = true;
      AddTab(&budget, title, DecodeEntities(a.href), &stack.back()->children);
      if (budget.Full()) {
        stats->truncated = true;
        break;
      }
    }
  }
  if (!saw_list && !saw_link) {
    *error = "This does not look like a bookmarks file.";
    return false;
  }
  // The bookmarks toolbar's own pages sit at the top; empty folders are dropped.
  std::vector<Node> top;
  for (size_t k = 0; k < root.children.size(); ++k) {
    Node& n = root.children[k];
    if (toolbar.count(k)) {
      for (Node& c : n.children) top.push_back(std::move(c));
    } else {
      top.push_back(std::move(n));
    }
  }
  // Drop folders that ended up empty, bottom-up without recursion on depth:
  // the tree is at most kMaxTreeDepth deep by construction.
  struct Pruner {
    static bool Prune(std::vector<Node>* nodes, int depth) {
      for (size_t k = 0; k < nodes->size();) {
        Node& n = (*nodes)[k];
        if (n.kind == Node::Kind::kFolder && depth < kHardDepth) Prune(&n.children, depth + 1);
        if (n.kind == Node::Kind::kFolder && n.children.empty()) {
          nodes->erase(nodes->begin() + static_cast<std::ptrdiff_t>(k));
        } else {
          ++k;
        }
      }
      return !nodes->empty();
    }
  };
  Pruner::Prune(&top, 0);
  *out = std::move(top);
  return true;
}

// ---- bookmarks -> plan ------------------------------------------------------------------------

Plan BookmarksPlan(const std::string& space_name, const std::string& icon,
                   std::vector<ProfileTree> trees, const ParseStats& stats) {
  Plan plan;
  plan.stats = stats;
  PlanSpace space;
  space.name = space_name;
  space.icon = icon;
  if (trees.size() == 1) {
    space.pinned = std::move(trees[0].nodes);
  } else {
    for (ProfileTree& t : trees) {
      if (t.nodes.empty()) continue;
      Node folder;
      folder.kind = Node::Kind::kFolder;
      folder.title = t.profile;
      folder.children = std::move(t.nodes);
      space.pinned.push_back(std::move(folder));
    }
  }
  plan.spaces.push_back(std::move(space));
  return plan;
}

// ---- Arc ---------------------------------------------------------------------------------------

namespace {

using Table = std::map<std::string, const Json*>;

// Arc stores keyed lists flat: ["id", {...}, "id", {...}]. Some versions list
// plain objects with an "id". Both are read.
void ReadTable(const Json* list, Table* out) {
  if (!list || !list->is_array()) return;
  for (size_t i = 0; i < list->size(); ++i) {
    const Json& a = (*list)[i];
    if (a.is_string() && i + 1 < list->size() && (*list)[i + 1].is_object()) {
      out->emplace(a.get<std::string>(), &(*list)[i + 1]);
      ++i;
    } else if (a.is_object()) {
      const std::string id = StringOf(Get(a, "id"));
      if (!id.empty()) out->emplace(id, &a);
    }
  }
}

struct ArcContext {
  Table items;
  Budget budget;
  std::set<std::string> visited;
};

enum class ArcKind { kTab, kFolder, kSplit, kOther };

ArcKind KindOfItem(const Json& item) {
  const Json* data = Get(item, "data");
  if (!data || !data->is_object()) return ArcKind::kOther;
  if (Get(*data, "tab")) return ArcKind::kTab;
  if (Get(*data, "list")) return ArcKind::kFolder;
  if (Get(*data, "splitView")) return ArcKind::kSplit;
  return ArcKind::kOther;
}

std::string TabTitle(const Json& item) {
  const Json* data = Get(item, "data");
  const Json* tab = data ? Get(*data, "tab") : nullptr;
  std::string title = tab ? StringOf(Get(*tab, "savedTitle")) : std::string();
  if (title.empty()) title = StringOf(Get(item, "title"));
  return title;
}

void ArcChildren(const Json& parent, int depth, ArcContext* ctx, std::vector<Node>* out);

void ArcOne(const std::string& id, int depth, ArcContext* ctx, std::vector<Node>* out) {
  auto it = ctx->items.find(id);
  if (it == ctx->items.end() || !ctx->visited.insert(id).second) return;
  const Json& item = *it->second;
  switch (KindOfItem(item)) {
    case ArcKind::kTab: {
      const Json* tab = Get(*Get(item, "data"), "tab");
      AddTab(&ctx->budget, TabTitle(item), tab ? StringOf(Get(*tab, "savedURL")) : std::string(), out);
      break;
    }
    case ArcKind::kFolder: {
      if (depth >= kMaxTreeDepth) {
        ArcChildren(item, depth + 1, ctx, out);
        break;
      }
      Node folder;
      folder.kind = Node::Kind::kFolder;
      folder.title = CleanTitle(StringOf(Get(item, "title")));
      ArcChildren(item, depth + 1, ctx, &folder.children);
      if (!folder.children.empty()) out->push_back(std::move(folder));
      break;
    }
    case ArcKind::kSplit: {
      std::vector<Node> panes;
      ArcChildren(item, depth + 1, ctx, &panes);
      std::vector<Node> tabs;
      for (Node& n : panes) {
        if (n.kind == Node::Kind::kTab) tabs.push_back(std::move(n));
        else for (Node& c : n.children) if (c.kind == Node::Kind::kTab) tabs.push_back(std::move(c));
      }
      if (tabs.size() < 2) {
        for (Node& t : tabs) out->push_back(std::move(t));
        break;
      }
      Node split;
      split.kind = Node::Kind::kSplit;
      size_t k = 0;
      for (; k < tabs.size() && k < SplitLayout::kMaxPanes; ++k) split.children.push_back(std::move(tabs[k]));
      out->push_back(std::move(split));
      for (; k < tabs.size(); ++k) out->push_back(std::move(tabs[k]));  // more than four stay plain
      break;
    }
    case ArcKind::kOther:
      break;
  }
}

void ArcChildren(const Json& parent, int depth, ArcContext* ctx, std::vector<Node>* out) {
  const Json* ids = Get(parent, "childrenIds");
  if (!ids || !ids->is_array() || depth > kHardDepth) return;
  size_t seen = 0;
  for (const Json& id : *ids) {
    if (++seen > 20000 || ctx->budget.Full()) {
      ctx->budget.stats->truncated = true;
      return;
    }
    if (id.is_string()) ArcOne(id.get<std::string>(), depth, ctx, out);
  }
}

// Every {"red","green","blue"} colour under |j| in document order.
void CollectColours(const Json& j, int depth, std::vector<RGB>* out) {
  if (depth > 10 || out->size() >= 12) return;
  if (j.is_object()) {
    auto num = [&j](const char* key, double* v) {
      const Json* c = Get(j, key);
      if (!c || !c->is_number()) return false;
      const double x = c->get<double>();
      if (!std::isfinite(x)) return false;
      *v = std::clamp(x, 0.0, 1.0);
      return true;
    };
    RGB c;
    if (num("red", &c.r) && num("green", &c.g) && num("blue", &c.b)) {
      out->push_back(c);
      return;
    }
    for (const auto& kv : j.items()) CollectColours(kv.value(), depth + 1, out);
  } else if (j.is_array()) {
    for (const Json& e : j) CollectColours(e, depth + 1, out);
  }
}

bool NearWhite(const RGB& c) {
  return c.r >= 0.9 && c.g >= 0.9 && c.b >= 0.9;
}

// The Mac's rules: a near-white colour falls back to the palette's mid tone;
// a gradient keeps its base colours (up to three); nothing usable = no theme.
std::optional<Theme> ArcTheme(const Json& window_theme) {
  if (!window_theme.is_object()) return std::nullopt;
  std::vector<RGB> found;
  if (const Json* bg = Get(window_theme, "background")) CollectColours(*bg, 0, &found);
  std::optional<RGB> mid;
  if (const Json* palette = Get(window_theme, "primaryColorPalette")) {
    std::vector<RGB> m;
    if (const Json* mt = Get(*palette, "midTone")) CollectColours(*mt, 0, &m);
    if (!m.empty()) mid = m[0];
  }
  std::vector<std::string> hex;
  auto add = [&hex](const RGB& c) {
    const std::string h = Hex(c);
    if (std::find(hex.begin(), hex.end(), h) == hex.end() && hex.size() < 3) hex.push_back(h);
  };
  for (const RGB& c : found) {
    if (NearWhite(c)) {
      if (mid && !NearWhite(*mid)) add(*mid);
    } else {
      add(c);
    }
  }
  if (hex.empty() && mid) add(*mid);
  if (hex.empty()) return std::nullopt;
  Theme theme = Theme::Presets()[0];
  theme.colors = hex;
  return theme;
}

std::string ArcIcon(const Json& space) {
  const Json* info = Get(space, "customInfo");
  const Json* type = info ? Get(*info, "iconType") : nullptr;
  if (!type || !type->is_object()) return std::string();
  for (const char* key : {"emoji_v2", "emoji"}) {
    const Json* e = Get(*type, key);
    if (!e) continue;
    if (e->is_string()) {
      const std::string s = e->get<std::string>();
      if (!s.empty() && s.size() <= 16 && ValidUtf8(s) &&
          std::none_of(s.begin(), s.end(), [](unsigned char c) { return IsControl(c); })) {
        return s;
      }
    } else if (e->is_number_integer()) {
      const int64_t cp = e->get<int64_t>();
      if (cp >= 0x80 && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF)) {
        std::string s;
        AppendUtf8(static_cast<uint32_t>(cp), &s);
        return s;
      }
    }
  }
  return std::string();
}

}  // namespace

bool ParseArc(const std::string& text, Plan* out, std::string* error) {
  *out = Plan();
  if (text.size() > kMaxFileBytes) {
    *error = "The file is too large.";
    return false;
  }
  if (!JsonDepthOk(text)) {
    *error = "The file is nested too deeply to be an Arc sidebar file.";
    return false;
  }
  Json root;
  if (!ParseJson(text, &root) || !root.is_object()) {
    *error = "This is not an Arc sidebar file (StorableSidebar.json).";
    return false;
  }
  // containers: sidebar.containers[*] (or containers at the top).
  std::vector<const Json*> containers;
  const Json* sidebar = Get(root, "sidebar");
  const Json* list = sidebar ? Get(*sidebar, "containers") : Get(root, "containers");
  if (list && list->is_array()) {
    for (const Json& c : *list) if (c.is_object()) containers.push_back(&c);
  }
  Table spaces;
  ArcContext ctx{{}, Budget{&out->stats}, {}};
  std::vector<std::string> top_apps;
  for (const Json* c : containers) {
    ReadTable(Get(*c, "spaces"), &spaces);
    ReadTable(Get(*c, "items"), &ctx.items);
    if (const Json* top = Get(*c, "topAppsContainerIDs"); top && top->is_array()) {
      for (const Json& id : *top) if (id.is_string()) top_apps.push_back(id.get<std::string>());
    }
  }
  if (spaces.empty() && ctx.items.empty()) {
    *error = "This is not an Arc sidebar file (StorableSidebar.json).";
    return false;
  }
  // Spaces in the order Arc lists them (the table is by id, so walk the lists again).
  std::vector<std::pair<std::string, const Json*>> ordered;
  for (const Json* c : containers) {
    const Json* sl = Get(*c, "spaces");
    if (!sl || !sl->is_array()) continue;
    for (size_t i = 0; i < sl->size(); ++i) {
      const Json& a = (*sl)[i];
      if (a.is_string() && i + 1 < sl->size() && (*sl)[i + 1].is_object()) {
        ordered.emplace_back(a.get<std::string>(), &(*sl)[i + 1]);
        ++i;
      } else if (a.is_object()) {
        ordered.emplace_back(StringOf(Get(a, "id")), &a);
      }
    }
  }
  std::set<std::string> seen_spaces;
  for (const auto& [id, space] : ordered) {
    if (!seen_spaces.insert(id).second) continue;
    PlanSpace ps;
    ps.name = CleanTitle(StringOf(Get(*space, "title")));
    if (ps.name.empty()) ps.name = "Arc Space";
    ps.icon = ArcIcon(*space);
    if (const Json* info = Get(*space, "customInfo")) {
      if (const Json* wt = Get(*info, "windowTheme")) ps.theme = ArcTheme(*wt);
    }
    // newContainerIDs: [{"pinned":…}, "<id>", {"unpinned":…}, "<id>"]
    std::string pinned_id, unpinned_id, mode;
    const Json* ncs = Get(*space, "newContainerIDs");
    if (ncs && ncs->is_array()) {
      for (const Json& e : *ncs) {
        if (e.is_object()) {
          mode = Get(e, "pinned") ? "pinned" : Get(e, "unpinned") ? "unpinned" : "";
        } else if (e.is_string()) {
          if (mode == "pinned") pinned_id = e.get<std::string>();
          else if (mode == "unpinned") unpinned_id = e.get<std::string>();
          mode.clear();
        }
      }
    }
    if (auto it = ctx.items.find(pinned_id); !pinned_id.empty() && it != ctx.items.end()) {
      ctx.visited.insert(pinned_id);
      ArcChildren(*it->second, 0, &ctx, &ps.pinned);
    }
    if (auto it = ctx.items.find(unpinned_id); !unpinned_id.empty() && it != ctx.items.end()) {
      ctx.visited.insert(unpinned_id);
      std::vector<Node> tabs;
      ArcChildren(*it->second, 0, &ctx, &tabs);
      ps.today = std::move(tabs);
    }
    out->spaces.push_back(std::move(ps));
  }
  // Favorites: the top-apps containers' tabs (a listed tab counts as well).
  for (const std::string& id : top_apps) {
    auto it = ctx.items.find(id);
    if (it == ctx.items.end()) continue;
    std::vector<Node> found;
    if (KindOfItem(*it->second) == ArcKind::kTab) {
      ctx.visited.insert(id);
      const Json* tab = Get(*Get(*it->second, "data"), "tab");
      AddTab(&ctx.budget, TabTitle(*it->second), tab ? StringOf(Get(*tab, "savedURL")) : std::string(), &found);
    } else {
      ctx.visited.insert(id);
      ArcChildren(*it->second, 0, &ctx, &found);
    }
    for (Node& n : found) {
      if (n.kind == Node::Kind::kTab) out->favorites.push_back(std::move(n));
    }
  }
  return true;
}

// ---- merging ---------------------------------------------------------------------------------

namespace {

struct MergeContext {
  std::set<std::string> known;  // addresses already in the space or favorites
  Counts* counts;
  int64_t now;
};

void NoteUrls(const Item& item, std::set<std::string>* known) {
  std::vector<const Item*> stack{&item};
  while (!stack.empty()) {
    const Item* it = stack.back();
    stack.pop_back();
    if (it->url) known->insert(*it->url);
    if (it->pinned_url) known->insert(*it->pinned_url);
    for (const Item& c : it->children) stack.push_back(&c);
  }
}

Item MakeTab(const Node& node, bool pinned, int64_t now) {
  Item t;
  t.id = NewUuid();
  t.title = node.title;
  t.url = node.url;
  if (pinned) t.pinned_url = node.url;
  t.last_active = now;
  return t;
}

// Adds |nodes| to |dest| (a pinned list, folder or today). Returns nothing;
// counts go into |ctx|.
void MergeNodes(const std::vector<Node>& nodes, std::vector<Item>* dest, bool pinned, int depth,
                MergeContext* ctx) {
  for (const Node& node : nodes) {
    switch (node.kind) {
      case Node::Kind::kTab: {
        if (!ctx->known.insert(node.url).second) {
          ctx->counts->skipped++;
          break;
        }
        dest->push_back(MakeTab(node, pinned, ctx->now));
        pinned ? ctx->counts->pinned++ : ctx->counts->tabs++;
        break;
      }
      case Node::Kind::kFolder: {
        if (!pinned || depth >= kHardDepth) {  // unpinned tabs have no folders
          MergeNodes(node.children, dest, pinned, depth + 1, ctx);
          break;
        }
        Item* folder = nullptr;
        bool created = false;
        for (Item& it : *dest) {
          if (it.is_folder && !it.IsSplit() && EqualNoCase(it.title, node.title)) {
            folder = &it;
            break;
          }
        }
        if (!folder) {
          Item f;
          f.id = NewUuid();
          f.is_folder = true;
          f.title = node.title.empty() ? "Folder" : node.title;
          f.last_active = ctx->now;
          dest->push_back(std::move(f));
          folder = &dest->back();
          created = true;
        }
        const int before = ctx->counts->Total();
        MergeNodes(node.children, &folder->children, true, depth + 1, ctx);
        if (created) {
          if (ctx->counts->Total() == before) {
            dest->pop_back();  // everything in it was already there
          } else {
            ctx->counts->folders++;
          }
        }
        break;
      }
      case Node::Kind::kSplit: {
        std::vector<Item> panes;
        for (const Node& c : node.children) {
          if (c.kind != Node::Kind::kTab) continue;
          if (!ctx->known.insert(c.url).second) {
            ctx->counts->skipped++;
            continue;
          }
          panes.push_back(MakeTab(c, pinned, ctx->now));
        }
        if (panes.size() >= 2 && panes.size() <= SplitLayout::kMaxPanes) {
          Item split;
          split.id = NewUuid();
          split.split = SplitLayout{false, {}};
          split.last_active = ctx->now;
          split.children = std::move(panes);
          ctx->counts->splits++;
          (pinned ? ctx->counts->pinned : ctx->counts->tabs) += static_cast<int>(split.children.size());
          dest->push_back(std::move(split));
        } else {
          for (Item& p : panes) {
            (pinned ? ctx->counts->pinned : ctx->counts->tabs)++;
            dest->push_back(std::move(p));
          }
        }
        break;
      }
    }
  }
}

}  // namespace

}  // namespace importer

namespace birch::core {

importer::Counts Store::ImportMerge(const importer::Plan& plan) {
  using namespace importer;
  Counts counts;
  const int64_t now = NowSeconds();
  // Favorites first, so a page that is already a favorite is not pinned again.
  std::set<std::string> favorite_urls;
  for (const Item& f : state_.favorites) NoteUrls(f, &favorite_urls);

  for (const PlanSpace& ps : plan.spaces) {
    Space* space = nullptr;
    for (Space& s : state_.spaces) {
      if (EqualNoCase(s.name, ps.name)) {
        space = &s;
        break;
      }
    }
    if (!space) {
      const std::string id = AddSpace(ps.name, ps.icon, ps.theme);
      space = MutableSpace(id);
      if (!space) continue;
      counts.spaces++;
    }
    MergeContext ctx{favorite_urls, &counts, now};
    for (const Item& p : space->pinned) NoteUrls(p, &ctx.known);
    for (const Item& t : space->today) NoteUrls(t, &ctx.known);
    MergeNodes(ps.pinned, &space->pinned, true, 0, &ctx);
    MergeNodes(ps.today, &space->today, false, 0, &ctx);
  }

  std::set<std::string> known = favorite_urls;
  for (const Node& n : plan.favorites) {
    if (n.kind != Node::Kind::kTab) continue;
    if (!known.insert(n.url).second) {
      counts.skipped++;
      continue;
    }
    state_.favorites.push_back(MakeTab(n, true, now));
    counts.favorites++;
  }
  if (counts.Total() > 0) dirty_ = true;
  return counts;
}

}  // namespace birch::core
