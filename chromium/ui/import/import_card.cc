#include "ui/import/import_card.h"

#include <algorithm>
#include <cstdlib>

#include "include/cef_task.h"

#include "app/import_files.h"
#include "core/codec.h"
#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;
namespace imp = core::importer;

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

constexpr int kLeaveMs = 160;  // how long the card's "leave" runs before the overlay hides
constexpr int kCardWidth = 420;
constexpr int kCardMaxHeight = 480;

const char kNote[] =
    "History is not imported yet. Passwords and cookies are never read.";

// Test runs: BIRCH_IMPORT_PICK = "a|b|": the path the n-th file dialog returns
// ("" = cancelled). Honoured only with BIRCH_HOME set; a real run never reads it.
bool TestPick(std::string* path) {
  if (!platform::IsTestRun()) return false;
  const std::string spec = platform::Env("BIRCH_IMPORT_PICK");
  if (spec.empty()) return false;
  static size_t index = 0;
  size_t start = 0;
  for (size_t i = 0; i < index; ++i) {
    start = spec.find('|', start);
    if (start == std::string::npos) {
      *path = std::string();
      return true;
    }
    ++start;
  }
  const size_t end = spec.find('|', start);
  *path = spec.substr(start, end == std::string::npos ? std::string::npos : end - start);
  ++index;
  return true;
}

size_t Folders(const std::vector<imp::Node>& nodes) {
  size_t n = 0;
  for (const imp::Node& node : nodes) {
    if (node.kind == imp::Node::Kind::kFolder) ++n;
    n += Folders(node.children);
  }
  return n;
}

std::string Pages(size_t n) { return std::to_string(n) + (n == 1 ? " page" : " pages"); }

}  // namespace

ImportCard::ImportCard(ImportHost* host)
    : host_(host), page_(engine::UiPage::Create("import", this, 0, false)) {}

ImportCard::~ImportCard() { *alive_ = false; }

void ImportCard::Attach(CefRefPtr<CefWindow> window) {
  window_ = window;
  overlay_ = window->AddOverlayView(page_->view(), CEF_DOCKING_MODE_CUSTOM, true);
  overlay_->SetVisible(false);
}

void ImportCard::SetOverlayVisible(bool visible) {
  overlay_visible_ = visible;
  if (overlay_ && overlay_->IsValid()) overlay_->SetVisible(visible);
}

void ImportCard::Place() {
  if (!open_ || !window_ || !overlay_ || !overlay_->IsValid()) return;
  const CefSize size = window_->GetSize();
  if (size.width <= 0 || size.height <= 0) return;
  const int width = std::clamp(size.width - 32, 260, kCardWidth);
  const int height = std::clamp(size.height - 48, 240, kCardMaxHeight);
  // The card hangs from a fixed line: its top never moves between steps.
  const int top = std::clamp(size.height / 10, 16, 96);
  overlay_->SetBounds(CefRect((size.width - width) / 2, top, width, std::min(height, size.height - top - 16)));
}

// ---- opening and closing ---------------------------------------------------------------------

void ImportCard::Reset() {
  step_ = "pick";
  source_ = nullptr;
  entries_.clear();
  plan_ = imp::Plan();
  trees_.clear();
  stats_ = imp::ParseStats();
  summary_.clear();
  detail_.clear();
  message_.clear();
  wash_.clear();
  awaiting_dialog_ = false;
  sources_.clear();
  for (const imp::Source& s : imp::Sources()) {
    uc::ImportSourceRow row;
    row.id = s.id;
    row.name = s.kind == imp::SourceKind::kHtml ? "Bookmarks file (HTML)" : s.name;
    row.kind = s.kind == imp::SourceKind::kArc ? "arc" : s.kind == imp::SourceKind::kHtml ? "html" : "chromium";
    row.icon = s.icon;
    // Only whether a Bookmarks file exists: nothing is opened until the person picks.
    row.found = s.kind != imp::SourceKind::kChromium || !app::import_files::FindProfiles(s.id).empty();
    sources_.push_back(std::move(row));
  }
}

void ImportCard::Show() {
  if (closing_ || !overlay_ || open_) return;
  open_ = true;
  ++generation_;
  Reset();
  SetOverlayVisible(true);
  Place();
  Send();
  page_->Focus();
  platform::Log("import: opened");
}

void ImportCard::Close(bool give_back) {
  if (!open_) return;
  open_ = false;
  const int generation = ++generation_;
  // The files and plans are dropped with the card; nothing is kept.
  entries_.clear();
  plan_ = imp::Plan();
  trees_.clear();
  pending_.clear();
  if (page_->ready()) page_->Send("import.hide", "{}");
  platform::Log("import: closed");
  if (!closing_) {
    CefPostDelayedTask(TID_UI,
                       new FnTask([this, generation, alive = alive_] {
                         if (!*alive || generation != generation_ || open_) return;
                         SetOverlayVisible(false);
                       }),
                       kLeaveMs);
  }
  if (give_back) host_->ImportGiveBack();
}

void ImportCard::BeginWindowClose() {
  if (closing_) return;
  closing_ = true;
  open_ = false;
  ++generation_;
  if (overlay_) {
    overlay_->Destroy();
    overlay_ = nullptr;
  }
  page_->CloseDetached();
}

bool ImportCard::closed() const { return page_->closed(); }

void ImportCard::OnUiCrashed() {
  platform::Log("import: page ended; closing the card");
  Close(false);
}

// ---- state to the page --------------------------------------------------------------------------

void ImportCard::Send() {
  uc::ImportState st;
  st.step = step_;
  host_->ImportLook(&st.colors, &st.background);
  st.sources = sources_;
  if (source_) {
    for (const uc::ImportSourceRow& r : sources_) {
      if (r.id == source_->id) st.chosen = r;
    }
  }
  for (const Entry& e : entries_) st.entries.push_back({e.id, e.title, e.detail, e.checked});
  st.summary = summary_;
  st.detail = detail_;
  st.message = message_;
  st.wash = wash_;
  st.note = kNote;
  const std::string json = uc::ImportStateJson(st);
  if (page_->ready()) {
    page_->Send("import.state", json);
    return;
  }
  pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                [](const auto& p) { return p.first == "import.state"; }),
                 pending_.end());
  pending_.emplace_back("import.state", json);
}

// ---- messages ------------------------------------------------------------------------------------

void ImportCard::OnUiMessage(const uc::Message& m) {
  switch (m.kind) {
    case uc::Kind::kUiReady: {
      std::vector<std::pair<std::string, std::string>> list;
      list.swap(pending_);
      for (const auto& p : list) page_->Send(p.first, p.second);
      break;
    }
    case uc::Kind::kImportSource:
      if (open_ && step_ == "pick" && !awaiting_dialog_) ChooseSource(m.text);
      break;
    case uc::Kind::kImportToggle:
      if (!open_ || step_ != "choose") break;
      for (Entry& e : entries_) {
        if (e.id == m.id) {
          e.checked = !e.checked;
          Send();
          break;
        }
      }
      break;
    case uc::Kind::kImportRun:
      if (open_ && step_ == "choose") Run();
      break;
    case uc::Kind::kImportBack:
      if (open_ && !awaiting_dialog_ && step_ != "pick") {
        Reset();
        Send();
      }
      break;
    case uc::Kind::kImportClose:
      Close(true);
      break;
    default:
      break;  // other pages' messages
  }
}

void ImportCard::Fail(const std::string& message) {
  step_ = "error";
  message_ = message;
  entries_.clear();
  platform::Log("import: failed");  // never the file's name or content
  Send();
}

void ImportCard::ChooseSource(const std::string& id) {
  source_ = imp::FindSource(id);
  if (!source_) return;
  entries_.clear();
  plan_ = imp::Plan();
  trees_.clear();
  message_.clear();
  if (source_->kind == imp::SourceKind::kChromium) {
    ReadChromium();
  } else {
    PickFile();
  }
}

void ImportCard::ReadChromium() {
  const std::vector<app::import_files::Profile> profiles = app::import_files::FindProfiles(source_->id);
  if (profiles.empty()) {
    Fail(std::string("No bookmarks were found for ") + source_->name + " on this computer.");
    return;
  }
  imp::ParseStats total;
  size_t unreadable = 0;
  for (const auto& profile : profiles) {
    std::string text, error;
    const auto read = app::import_files::ReadCapped(profile.path, imp::kMaxFileBytes, true, &text);
    std::vector<imp::Node> nodes;
    imp::ParseStats stats;
    if (read != app::import_files::ReadResult::kOk ||
        !imp::ParseChromiumBookmarks(text, &nodes, &stats, &error)) {
      ++unreadable;
      continue;
    }
    total.items += stats.items;
    total.rejected += stats.rejected;
    total.truncated = total.truncated || stats.truncated;
    if (!nodes.empty()) trees_.push_back({profile.name, std::move(nodes)});
  }
  stats_ = total;
  platform::Log("import: read profiles=" + std::to_string(profiles.size()) + " unreadable=" +
                std::to_string(unreadable) + " pages=" + std::to_string(total.items) +
                " rejected=" + std::to_string(total.rejected));
  if (trees_.empty()) {
    Fail(unreadable == profiles.size()
             ? std::string("The bookmarks of ") + source_->name + " could not be read."
             : std::string("There are no http or https bookmarks in ") + source_->name + ".");
    return;
  }
  BuildBookmarkEntries();
}

void ImportCard::PickFile() {
  const bool arc = source_->kind == imp::SourceKind::kArc;
  awaiting_dialog_ = true;
  ++dialogs_opened_;
  std::string test_path;
  if (TestPick(&test_path)) {
    // Posted, as a real dialog answers later; a test run never opens a dialog.
    CefPostTask(TID_UI, new FnTask([this, test_path, alive = alive_] {
                  if (*alive) Picked(test_path);
                }));
    return;
  }
  const std::string title = arc ? "Choose Arc's StorableSidebar.json" : "Choose a bookmarks file (HTML)";
  const std::vector<std::string> filters =
      arc ? std::vector<std::string>{"Arc sidebar file|.json"}
          : std::vector<std::string>{"Bookmarks file|.html;.htm"};
  const bool opened = page_->RunFileDialog(title, filters, [this, alive = alive_](const std::string& path) {
    if (*alive) Picked(path);
  });
  if (!opened) {
    awaiting_dialog_ = false;
    Fail("The file chooser could not be opened.");
  }
}

void ImportCard::Picked(const std::string& path) {
  awaiting_dialog_ = false;
  if (!open_ || step_ != "pick" || !source_) return;
  if (path.empty()) {  // cancelled: back to the list, nothing read
    platform::Log("import: file choice cancelled");
    source_ = nullptr;
    Send();
    return;
  }
  std::string text, error;
  const auto read = app::import_files::ReadCapped(path, imp::kMaxFileBytes, false, &text);
  if (read != app::import_files::ReadResult::kOk) {
    Fail(app::import_files::Describe(read));
    return;
  }
  if (source_->kind == imp::SourceKind::kArc) {
    if (!imp::ParseArc(text, &plan_, &error)) {
      Fail(error);
      return;
    }
    stats_ = plan_.stats;
    BuildArcEntries();
  } else {
    std::vector<imp::Node> nodes;
    if (!imp::ParseBookmarksHtml(text, &nodes, &stats_, &error)) {
      Fail(error);
      return;
    }
    if (nodes.empty()) {
      Fail("There are no http or https bookmarks in that file.");
      return;
    }
    trees_.push_back({"Bookmarks", std::move(nodes)});
    BuildBookmarkEntries();
  }
}

void ImportCard::BuildArcEntries() {
  for (size_t i = 0; i < plan_.spaces.size(); ++i) {
    const imp::PlanSpace& sp = plan_.spaces[i];
    Entry e;
    e.id = core::NewUuid();
    e.space = static_cast<int>(i);
    e.title = (sp.icon.empty() ? std::string() : sp.icon + " ") + sp.name;
    e.detail = Pages(imp::CountTabs(sp.pinned)) + " pinned, " + Pages(imp::CountTabs(sp.today)) +
               " unpinned, " + std::to_string(Folders(sp.pinned)) +
               (Folders(sp.pinned) == 1 ? " folder" : " folders");
    entries_.push_back(std::move(e));
  }
  if (!plan_.favorites.empty()) {
    Entry e;
    e.id = core::NewUuid();
    e.favorites = true;
    e.title = "Favorites";
    e.detail = Pages(plan_.favorites.size());
    entries_.push_back(std::move(e));
  }
  platform::Log("import: found spaces=" + std::to_string(plan_.spaces.size()) +
                " favorites=" + std::to_string(plan_.favorites.size()) +
                " rejected=" + std::to_string(stats_.rejected));
  if (entries_.empty()) {
    Fail("There is nothing to import in that file.");
    return;
  }
  step_ = "choose";
  Send();
}

void ImportCard::BuildBookmarkEntries() {
  for (size_t i = 0; i < trees_.size(); ++i) {
    Entry e;
    e.id = core::NewUuid();
    e.tree = static_cast<int>(i);
    e.title = trees_[i].profile == "Bookmarks" && source_->kind == imp::SourceKind::kHtml
                  ? std::string("Bookmarks in this file")
                  : "Profile: " + trees_[i].profile;
    e.detail = Pages(imp::CountTabs(trees_[i].nodes)) + ", " + std::to_string(Folders(trees_[i].nodes)) +
               (Folders(trees_[i].nodes) == 1 ? " folder" : " folders");
    entries_.push_back(std::move(e));
  }
  platform::Log("import: found profiles=" + std::to_string(trees_.size()) +
                " pages=" + std::to_string(stats_.items) + " rejected=" + std::to_string(stats_.rejected));
  step_ = "choose";
  Send();
}

void ImportCard::Run() {
  imp::Plan plan;
  if (source_->kind == imp::SourceKind::kArc) {
    for (const Entry& e : entries_) {
      if (!e.checked) continue;
      if (e.space >= 0) plan.spaces.push_back(plan_.spaces[static_cast<size_t>(e.space)]);
      if (e.favorites) plan.favorites = plan_.favorites;
    }
  } else {
    std::vector<imp::ProfileTree> chosen;
    for (const Entry& e : entries_) {
      if (e.checked && e.tree >= 0) chosen.push_back(trees_[static_cast<size_t>(e.tree)]);
    }
    if (!chosen.empty()) {
      plan = imp::BookmarksPlan(source_->name, source_->icon, std::move(chosen), stats_);
    }
  }
  if (plan.spaces.empty() && plan.favorites.empty()) return;  // nothing ticked
  wash_.clear();
  for (const imp::PlanSpace& sp : plan.spaces) {
    if (sp.theme) {
      wash_ = sp.theme->colors;
      break;
    }
  }
  counts_ = host_->ImportApply(plan);
  ++imports_done_;
  summary_ = imp::CountsText(counts_);
  detail_.clear();
  if (counts_.skipped > 0) {
    detail_ = std::to_string(counts_.skipped) + (counts_.skipped == 1 ? " page was" : " pages were") +
              " already there.";
  }
  if (stats_.truncated) detail_ += std::string(detail_.empty() ? "" : " ") + "Only the first 50,000 pages were read.";
  entries_.clear();
  plan_ = imp::Plan();
  trees_.clear();
  step_ = "done";
  platform::Log("import: done spaces=" + std::to_string(counts_.spaces) +
                " folders=" + std::to_string(counts_.folders) + " pinned=" + std::to_string(counts_.pinned) +
                " splits=" + std::to_string(counts_.splits) + " tabs=" + std::to_string(counts_.tabs) +
                " favorites=" + std::to_string(counts_.favorites) + " skipped=" + std::to_string(counts_.skipped));
  Send();
}

}  // namespace birch::ui
