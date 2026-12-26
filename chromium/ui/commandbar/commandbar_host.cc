#include "ui/commandbar/commandbar_host.h"

#include "include/cef_task.h"

#include "core/codec.h"
#include "core/typed_url.h"
#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;

namespace {

class SuggestTask : public CefTask {
 public:
  explicit SuggestTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(SuggestTask);
};

}  // namespace

CommandBarHost::CommandBarHost(CommandBarActions* actions, bool is_private)
    : actions_(actions),
      is_private_(is_private),
      // A see-through page where the patched CEF allows it (chromium/cef-patches):
      // the page then draws the Mac's rounded, shadowed panel itself.
      page_(engine::UiPage::Create("commandbar", this, 0, is_private, true)) {}

CommandBarHost::~CommandBarHost() {
  *alive_ = false;
  CancelSuggestions();
}

void CommandBarHost::Send(const std::string& name, const std::string& json) {
  if (page_->ready()) {
    page_->Send(name, json);
  } else {
    pending_.emplace_back(name, json);  // sent in order once the page is up
  }
}

void CommandBarHost::FlushPending() {
  std::vector<std::pair<std::string, std::string>> list;
  list.swap(pending_);
  for (const auto& p : list) {
    page_->Send(p.first, p.second);
  }
}

void CommandBarHost::CancelSuggestions() {
  ++suggest_generation_;
  if (suggest_req_) {
    suggest_req_->Cancel();
    suggest_req_.reset();
  }
  suggestions_.clear();
  suggestions_for_.clear();
  last_query_.clear();
}

void CommandBarHost::ScheduleSuggestions(const std::string& raw, bool can_suggest) {
  const int generation = ++suggest_generation_;
  if (suggest_req_) {
    suggest_req_->Cancel();
    suggest_req_.reset();
  }
  if (!can_suggest || is_private_ ||
      (mode_ != Mode::kNew && mode_ != Mode::kEdit) ||
      !actions_->BarSearchSuggestionsEnabled()) {
    return;
  }
  const std::string q = core::TrimSpaces(raw);
  if (q.size() < 2) return;
  CefPostDelayedTask(
      TID_UI,
      new SuggestTask([this, alive = alive_, generation, q] {
        if (!*alive || generation != suggest_generation_ || is_private_ ||
            (mode_ != Mode::kNew && mode_ != Mode::kEdit) ||
            !actions_->BarSearchSuggestionsEnabled()) {
          return;
        }
        std::string url;
        if (platform::IsTestRun()) {
          const std::string test_tmpl = platform::Env("BIRCH_SUGGEST_URL");
          if (!test_tmpl.empty()) url = core::FillSuggestTemplate(test_tmpl, q);
        }
        if (url.empty()) {
          url = core::SuggestionUrl(actions_->BarSearchTemplate(), q);
        }
        if (url.empty()) return;
        suggest_req_ = engine::FetchSuggestions(
            url, [this, alive, generation, q](const std::string& body) {
              if (!*alive || generation != suggest_generation_ || is_private_ ||
                  (mode_ != Mode::kNew && mode_ != Mode::kEdit) ||
                  !actions_->BarSearchSuggestionsEnabled()) {
                return;
              }
              suggest_req_.reset();
              if (core::TrimSpaces(last_query_) != q) return;
              suggestions_ = core::ParseSuggestionsJson(body);
              suggestions_for_ = q;
              core::SuggestInput in = actions_->BarSuggestInput(last_query_);
              in.suggestions = suggestions_;
              in.suggestions_for = suggestions_for_;
              results_ = core::Suggest(in);
              if (page_->ready()) {
                page_->Send("bar.results",
                            uc::CommandBarResultsJson(last_query_, results_));
              }
              actions_->BarRowsChanged(results_.size());
            });
      }),
      180);
}

void CommandBarHost::ShowBar(bool edit, const std::string& text,
                             const std::vector<std::string>& colors,
                             const std::string& background) {
  CancelSuggestions();
  mode_ = edit ? Mode::kEdit : Mode::kNew;
  results_.clear();
  switcher_ids_.clear();
  pending_.clear();  // an older request that never got drawn
  Send("bar.show",
       uc::CommandBarShowJson(edit ? "edit" : "new", text, is_private_, colors, background));
}

void CommandBarHost::ShowSwitcher(const std::vector<uc::SwitcherTab>& tabs,
                                  const std::string& selected_id,
                                  const std::string& modifier,
                                  const std::vector<std::string>& colors,
                                  const std::string& background) {
  CancelSuggestions();
  mode_ = Mode::kSwitcher;
  results_.clear();
  switcher_ids_.clear();
  for (const uc::SwitcherTab& t : tabs) {
    switcher_ids_.push_back(t.id);
  }
  pending_.clear();
  Send("switcher.show",
       uc::SwitcherShowJson(tabs, selected_id, modifier, is_private_, colors, background));
}

void CommandBarHost::Hide() {
  CancelSuggestions();
  mode_ = Mode::kHidden;
  results_.clear();
  switcher_ids_.clear();
  pending_.clear();
  if (page_->ready()) {
    page_->Send("bar.hide", "{}");
  }
}

void CommandBarHost::OnUiMessage(const uc::Message& m) {
  switch (m.kind) {
    case uc::Kind::kUiReady:
      if (page_->transparent()) page_->Send("bar.glass", "{\"glass\":true}");
      FlushPending();
      break;
    case uc::Kind::kCommandBarQuery:
      if (mode_ == Mode::kNew || mode_ == Mode::kEdit) {
        last_query_ = m.text;
        core::SuggestInput in = actions_->BarSuggestInput(m.text);
        in.suggestions = suggestions_;
        in.suggestions_for = suggestions_for_;
        results_ = core::Suggest(in);
        page_->Send("bar.results", uc::CommandBarResultsJson(m.text, results_));
        actions_->BarRowsChanged(results_.size());
        const std::string q = core::TrimSpaces(m.text);
        const bool can_suggest =
            q.size() >= 2 && !(in.bangs && in.bangs->Resolve(q)) &&
            !core::UrlFromTyped(q).has_value();
        ScheduleSuggestions(m.text, can_suggest);
      }
      break;
    case uc::Kind::kCommandBarSubmit:
      if (mode_ == Mode::kNew || mode_ == Mode::kEdit) {
        actions_->BarSubmit(m.text);
      }
      break;
    case uc::Kind::kCommandBarPick:
      if (mode_ == Mode::kNew || mode_ == Mode::kEdit) {
        for (const core::SuggestResult& r : results_) {
          if (r.key != m.text) {
            continue;
          }
          std::string target = r.target;
          switch (r.action) {
            case core::SuggestResult::Action::kGo:
              actions_->BarGo(target);
              break;
            case core::SuggestResult::Action::kTab:
              actions_->BarSelectTab(target);
              break;
            case core::SuggestResult::Action::kCommand:
              actions_->BarRunCommand(target);
              break;
          }
          return;
        }
        platform::Log("commandbar: pick of a row it did not send ignored");
      }
      break;
    case uc::Kind::kCommandBarCancel:
      if (mode_ == Mode::kNew || mode_ == Mode::kEdit) {
        actions_->BarCancelled();
      }
      break;
    case uc::Kind::kSwitcherRelease:
      if (mode_ == Mode::kSwitcher) {
        actions_->SwitcherReleased();
      }
      break;
    case uc::Kind::kSwitcherCancel:
      if (mode_ == Mode::kSwitcher) {
        actions_->SwitcherCancelled();
      }
      break;
    case uc::Kind::kSwitcherPick:
      if (mode_ == Mode::kSwitcher) {
        for (const std::string& id : switcher_ids_) {
          if (id == m.id) {
            actions_->SwitcherPicked(id);
            return;
          }
        }
        platform::Log("commandbar: switcher pick of a tab it does not show ignored");
      }
      break;
    default:
      break;  // other pages' messages
  }
}

void CommandBarHost::OnUiCrashed() {
  platform::Log("commandbar: page ended; reloading");
  actions_->BarCancelled();  // while it still counts as open: this hides its overlay
  mode_ = Mode::kHidden;
}

}  // namespace birch::ui
