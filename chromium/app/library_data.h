// What the Library shows besides the archive: history (history.json) and the
// downloads list (downloads.json), owned by the app for the whole run (UI
// thread only). Windows ask this module; this module never talks to a page.
//
//  * History: normal windows record a page when it finishes loading
//    (RecordVisit); private windows never call it. Saved 3 s after a change
//    (spec/saved-data.md), and at quit.
//  * Downloads: fed by the engine's download observer (start, progress, end).
//    Finished downloads of normal windows go to downloads.json (the last 30)
//    at once; private ones stay in memory, are shown to private windows only
//    and are dropped when the last private window closes.
//  * Clear Browsing Data and Forget This Site clear both through the
//    clearers registered with app/clear_data.h (SetHistoryClearer,
//    SetDownloadsClearer).
//  * Opening or showing a downloaded file goes only to a file Birch recorded
//    for a download id, directly inside the Downloads folder (CLAUDE.md ▸
//    History, downloads and Library).
//
// Owner: wave-3 agent 8 (cx-peek-split-library).
#ifndef BIRCH_APP_LIBRARY_DATA_H_
#define BIRCH_APP_LIBRARY_DATA_H_

#include <cstdint>
#include <functional>
#include <string>

#include "core/downloads.h"
#include "core/history.h"

namespace birch::app::library {

enum class Change { kHistory, kDownloads };

// Loads history.json and downloads.json from |profile_dir| and registers the
// clearers and the engine's download observer. Before CEF starts.
void Init(const std::string& profile_dir);
// One listener (the shell): history changed, or downloads changed (progress
// is coalesced to about 6 a second).
void SetChangeListener(std::function<void(Change)> listener);
// Writes both files now (quit).
void SaveNow();

// ---- history (normal windows only) ----
void RecordVisit(const std::string& url, const std::string& title);
const core::History& History();
// Settings ▸ Memory & Storage ▸ Remove history after: forgets pages last visited
// more than |days| ago (0 = never remove). Saves and tells the listener.
size_t PruneHistory(double days);
// Library ▸ History, ×. False when the page is not in the list.
bool ForgetHistoryUrl(const std::string& url);

// ---- downloads ----
const core::DownloadList& Downloads();
// Takes the entry off the list; the file stays. A running download is
// cancelled first. False for an unknown id.
bool RemoveDownload(const std::string& id);
enum class OpenResult { kOpened, kShownInFolder, kMissing, kRefused };
// Open the file / show it in the file manager. A program, script or
// shortcut is shown in its folder instead of being opened. Refused unless
// |id| is a finished download Birch recorded whose file is directly inside
// the Downloads folder. Test runs launch nothing (LastActionForTest).
OpenResult OpenDownload(const std::string& id);
OpenResult ShowDownload(const std::string& id);
// downloads.show: the Downloads folder in the file manager. False when the
// file manager could not be asked. Test runs launch nothing
// (LastActionForTest is "folder").
bool ShowDownloadsFolder();
// The last window of a kind closed: forget private downloads.
void PrivateWindowsClosed();
// "open:<name>" / "show:<name>" for the last open or show, "" before any.
std::string LastActionForTest();
// Test runs: a stand-in clock for history and downloads (0 = the real one).
void SetClockForTest(int64_t now);

}  // namespace birch::app::library

#endif  // BIRCH_APP_LIBRARY_DATA_H_
