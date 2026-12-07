// The downloads list (the Mac's DownloadRecord / downloads.json, CLAUDE.md ▸
// "Download flight and progress"), engine-free and without files.
//
// downloads.json (edition-specific, same shape as the Mac's): an array of
// {path, bytes, finished}, the last 30 FINISHED downloads of normal windows,
// newest first. Failed, running and private downloads are never written.
// Private downloads are kept in memory only, shown only to private windows,
// and forgotten when the last private window closes.
//
// Records have ids made here (UUIDs, per run, never saved). The Library
// refers to a download by that id only; the path always comes from this
// list, which only Birch's own downloads (or Birch's own downloads.json)
// fill, never a page or a channel message.
//
// Owner: wave-3 agent 8 (cx-peek-split-library).
#ifndef BIRCH_CORE_DOWNLOADS_H_
#define BIRCH_CORE_DOWNLOADS_H_

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace birch::core {

constexpr size_t kSavedDownloads = 30;
constexpr size_t kListedDownloads = 100;  // finished ones kept in memory

struct SavedDownload {
  std::string path;
  int64_t bytes = 0;
  int64_t finished = 0;
};
bool DecodeDownloads(const std::string& text, std::vector<SavedDownload>* out,
                     std::string* error);
std::string EncodeDownloads(const std::vector<SavedDownload>& list);

struct DownloadRecord {
  enum class State { kRunning, kDone, kFailed };
  std::string id;    // UUID, this run only
  std::string path;  // where Birch saved it
  std::string name;  // the file name (last path component)
  State state = State::kRunning;
  int64_t received = 0;
  int64_t total = 0;  // 0 = the server didn't say
  int64_t started = 0, finished = 0;
  bool is_private = false;
  uint32_t engine_id = 0;  // the engine's id while running (not saved)
  double Fraction() const;  // 0..1; 0 while the size is unknown
};

// The last path component ("/a/b.pdf" -> "b.pdf", "C:\a\b.pdf" -> "b.pdf").
std::string FileNameOf(const std::string& path);
// Types that run code when opened (programs, scripts, shortcuts, installers,
// desktop entries): the Library shows them in their folder instead of
// opening them.
bool IsRiskyToOpen(const std::string& file_name);
// True when |path| is directly inside |dir| (lexically: no "..", no further
// folders, no trailing separator).
bool IsDirectlyIn(const std::string& path, const std::string& dir);

class DownloadList {
 public:
  // The saved list, newest first (a file's order is kept).
  void LoadSaved(const std::vector<SavedDownload>& saved);

  // A download began; returns its record's id.
  std::string Start(uint32_t engine_id, const std::string& path,
                    bool is_private, int64_t now);
  // Progress of a running download; false when unknown.
  bool Progress(uint32_t engine_id, bool is_private, int64_t received,
                int64_t total);
  // The download ended; false when unknown (it is added as a finished entry
  // then, so nothing a person downloaded is lost from the list).
  bool Finish(uint32_t engine_id, const std::string& path, bool ok,
              int64_t bytes, bool is_private, int64_t now);

  const DownloadRecord* Find(const std::string& id) const;
  // The records a window shows (private windows see only private ones),
  // newest first.
  std::vector<DownloadRecord> Visible(bool is_private) const;
  // No file is touched. A running download's later end is ignored.
  bool Remove(const std::string& id);
  // Removes finished (not running) normal-window records finished at or
  // after |since| (0 = all). Returns how many.
  size_t ClearFinished(int64_t since);
  void PurgePrivate();
  bool HasPrivate() const;

  // What downloads.json holds: finished, normal, newest first, at most 30.
  std::vector<SavedDownload> ForSave() const;
  // Aggregate of the running downloads a window shows: count, and the
  // combined fraction (0..1; -1 when no running download knows its size).
  // |skip|: engine ids left out (downloads whose icon is still flying to the
  // Library button count once it lands).
  int RunningCount(bool is_private, const std::set<uint32_t>* skip = nullptr) const;
  double RunningFraction(bool is_private, const std::set<uint32_t>* skip = nullptr) const;

 private:
  void Trim();
  std::vector<DownloadRecord> records_;  // newest first
  // Running downloads taken off the list: their ending is not listed again.
  std::vector<std::pair<uint32_t, bool>> dismissed_;
};

// <profile>/downloads.json. Missing = empty (true); undecodable = empty
// (false). Saving writes "[]" when nothing is left.
bool LoadDownloadsFile(const std::string& profile_dir, DownloadList* list);
bool SaveDownloadsFile(const std::string& profile_dir, const DownloadList& list);

}  // namespace birch::core

#endif  // BIRCH_CORE_DOWNLOADS_H_
