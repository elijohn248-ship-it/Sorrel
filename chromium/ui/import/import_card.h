// Import from Another Browser: the card (the UI page chromium/ui/web/import/
// in a window overlay) and the work behind it. Steps, as the Mac's card:
// pick (which browser) -> choose (what was found, tick what to bring) ->
// done (counts). Normal windows only; private windows have no card.
//
// Rules this file keeps (CLAUDE.md ▸ Chromium edition ▸ Browser import):
//  * The page sends only a browser id from a fixed list, a row id the app
//    sent, and button presses (core/ui_channel: import.*). No path, address
//    or file content travels from a page.
//  * A file for Arc or a bookmarks HTML comes from the system's file chooser
//    that this class opens (UiPage::RunFileDialog); nothing is read until the
//    person has chosen it. Test runs (BIRCH_HOME) may take the paths from
//    BIRCH_IMPORT_PICK ("a|b", one per dialog, "" = cancelled) instead.
//  * Chromium-family bookmarks are found only in the current user's standard
//    folders (app/import_files.h) and read only after the person picks that
//    browser in the card. Read-only; nothing is copied or kept.
//  * Log lines carry counts only, never a title or an address.
//
// Owner: wave-3 agent 8 (cx-peek-split-library), with ui/web/import/.
#ifndef BIRCH_UI_IMPORT_IMPORT_CARD_H_
#define BIRCH_UI_IMPORT_IMPORT_CARD_H_

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_window.h"

#include "core/import.h"
#include "core/ui_channel.h"
#include "engine/ui_page.h"

namespace birch::ui {

// What the card asks its window.
class ImportHost {
 public:
  virtual ~ImportHost() = default;
  // The colours the card is drawn in ("#RRGGBB" list, surround colour).
  virtual void ImportLook(std::vector<std::string>* colors, std::string* background) = 0;
  // Puts |plan| into the profile by the merging rules (core::Store::ImportMerge),
  // saves and refreshes the sidebar. Returns what was added.
  virtual core::importer::Counts ImportApply(const core::importer::Plan& plan) = 0;
  // The card closed from the keyboard: give the keyboard back to the page.
  virtual void ImportGiveBack() = 0;
  virtual void ImportPieceClosed() {}
};

class ImportCard : public engine::UiPageObserver {
 public:
  explicit ImportCard(ImportHost* host);
  ~ImportCard() override;

  // Adds the (hidden) overlay to |window|. Call once, in OnWindowCreated.
  void Attach(CefRefPtr<CefWindow> window);
  // Opens the card on the first step; no-op while it is open.
  void Show();
  void Close(bool give_back);
  // Puts the overlay where it belongs (after a layout).
  void Place();

  bool is_open() const { return open_; }

  // The window is closing: remove the overlay and close the card's page.
  void BeginWindowClose();
  bool closed() const;

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message& message) override;
  void OnUiCrashed() override;
  void OnUiClosed() override { host_->ImportPieceClosed(); }

  // Tests (BIRCH_HOME runs).
  engine::UiPage* page() const { return page_.get(); }
  const std::string& step() const { return step_; }
  const std::string& last_summary() const { return summary_; }
  const core::importer::Counts& last_counts() const { return counts_; }
  int imports_done() const { return imports_done_; }
  int dialogs_opened() const { return dialogs_opened_; }

 private:
  struct Entry {
    std::string id, title, detail;
    bool checked = true;
    int space = -1;         // Arc: index in plan_.spaces
    bool favorites = false;  // Arc: the favorites row
    int tree = -1;           // bookmarks: index in trees_
  };

  void Reset();
  void ChooseSource(const std::string& id);
  void ReadChromium();
  void PickFile();
  void Picked(const std::string& path);
  void BuildArcEntries();
  void BuildBookmarkEntries();
  void Run();
  void Fail(const std::string& message);
  void SetOverlayVisible(bool visible);
  void Send();

  ImportHost* host_;
  std::unique_ptr<engine::UiPage> page_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefOverlayController> overlay_;
  bool open_ = false, overlay_visible_ = false, closing_ = false, awaiting_dialog_ = false;
  int generation_ = 0;
  std::string step_ = "pick";
  const core::importer::Source* source_ = nullptr;
  std::vector<Entry> entries_;
  std::vector<core::ui_channel::ImportSourceRow> sources_;
  core::importer::Plan plan_;                       // Arc
  std::vector<core::importer::ProfileTree> trees_;  // bookmarks
  core::importer::ParseStats stats_;
  core::importer::Counts counts_;
  std::string summary_, detail_, message_;
  std::vector<std::string> wash_;
  int imports_done_ = 0, dialogs_opened_ = 0;
  std::vector<std::pair<std::string, std::string>> pending_;  // until ui.ready
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_IMPORT_IMPORT_CARD_H_
