#include "core/downloads.h"

#include <algorithm>

#include "core/codec.h"
#include "core/decoder.h"
#include "core/json.h"

namespace birch::core {

bool DecodeDownloads(const std::string& text, std::vector<SavedDownload>* out,
                     std::string* error) {
  Json v;
  Decoder d;
  if (!ParseJson(text, &v)) {
    *error = "dataCorrupted at ";
    return false;
  }
  std::vector<SavedDownload> list;
  if (d.Array(v, "")) {
    for (size_t i = 0; i < v.size() && d.ok(); ++i) {
      const std::string p = JoinIndex("", i);
      SavedDownload s;
      if (!d.Object(v[i], p)) break;
      const Json* path = d.Field(v[i], "path", p, true, "String");
      if (!path || !d.String(*path, JoinKey(p, "path"), &s.path)) break;
      const Json* bytes = d.Field(v[i], "bytes", p, true, "Int");
      if (!bytes || !d.Int(*bytes, JoinKey(p, "bytes"), &s.bytes)) break;
      const Json* fin = d.Field(v[i], "finished", p, true, "Date");
      if (!fin || !d.Date(*fin, JoinKey(p, "finished"), &s.finished)) break;
      list.push_back(s);
    }
  }
  if (!d.ok()) {
    *error = d.error();
    return false;
  }
  *out = list;
  return true;
}

std::string EncodeDownloads(const std::vector<SavedDownload>& list) {
  Json a = Json::array();
  for (const SavedDownload& s : list) {
    a.push_back({{"path", s.path},
                 {"bytes", s.bytes},
                 {"finished", FormatIso8601(s.finished)}});
  }
  return DumpJson(a);
}

double DownloadRecord::Fraction() const {
  if (state == State::kDone) return 1;
  if (total <= 0) return 0;
  return std::min(1.0, std::max(0.0, static_cast<double>(received) /
                                         static_cast<double>(total)));
}

std::string FileNameOf(const std::string& path) {
  size_t cut = path.find_last_of("/\\");
  return cut == std::string::npos ? path : path.substr(cut + 1);
}

bool IsRiskyToOpen(const std::string& file_name) {
  static const char* const kRisky[] = {
      "exe", "com", "scr", "bat", "cmd", "msi", "msp", "ps1", "psm1", "vbs",
      "vbe", "js", "jse", "wsf", "wsh", "hta", "cpl", "lnk", "url", "reg",
      "jar", "dll", "sys", "pif", "gadget", "appref-ms", "msix", "appx",
      "sh", "bash", "run", "bin", "appimage", "desktop", "deb", "rpm",
      "py", "pl", "rb", "command", "app", "pkg", "dmg", "iso", "chm"};
  const std::string name = ToLowerAscii(file_name);
  const size_t dot = name.find_last_of('.');
  if (dot == std::string::npos) return true;  // no type: could be a program
  const std::string ext = name.substr(dot + 1);
  for (const char* r : kRisky) {
    if (ext == r) return true;
  }
  return false;
}

bool IsDirectlyIn(const std::string& path, const std::string& dir) {
  if (dir.empty() || path.size() <= dir.size()) return false;
  std::string prefix = dir;
  if (prefix.back() != '/' && prefix.back() != '\\') prefix += '/';
  std::string p = path;
  std::string q = prefix;
  std::replace(p.begin(), p.end(), '\\', '/');
  std::replace(q.begin(), q.end(), '\\', '/');
#if defined(_WIN32)
  p = ToLowerAscii(p);  // Windows paths ignore case
  q = ToLowerAscii(q);
#endif
  if (p.compare(0, q.size(), q) != 0) return false;
  const std::string rest = p.substr(q.size());
  return !rest.empty() && rest.find('/') == std::string::npos &&
         rest != "." && rest != "..";
}

void DownloadList::LoadSaved(const std::vector<SavedDownload>& saved) {
  std::vector<DownloadRecord> loaded;
  for (const SavedDownload& s : saved) {
    if (loaded.size() >= kSavedDownloads) break;
    DownloadRecord r;
    r.id = NewUuid();
    r.path = s.path;
    r.name = FileNameOf(s.path);
    r.state = DownloadRecord::State::kDone;
    r.received = r.total = s.bytes;
    r.started = r.finished = s.finished;
    loaded.push_back(std::move(r));
  }
  records_ = std::move(loaded);
}

std::string DownloadList::Start(uint32_t engine_id, const std::string& path,
                                bool is_private, int64_t now) {
  DownloadRecord r;
  r.id = NewUuid();
  r.path = path;
  r.name = FileNameOf(path);
  r.started = now;
  r.is_private = is_private;
  r.engine_id = engine_id;
  records_.insert(records_.begin(), r);
  return r.id;
}

bool DownloadList::Progress(uint32_t engine_id, bool is_private,
                            int64_t received, int64_t total) {
  for (DownloadRecord& r : records_) {
    if (r.state == DownloadRecord::State::kRunning && r.engine_id == engine_id &&
        r.is_private == is_private) {
      r.received = std::max<int64_t>(0, received);
      r.total = std::max<int64_t>(0, total);
      return true;
    }
  }
  return false;
}

bool DownloadList::Finish(uint32_t engine_id, const std::string& path, bool ok,
                          int64_t bytes, bool is_private, int64_t now) {
  for (auto it = dismissed_.begin(); it != dismissed_.end(); ++it) {
    if (*it == std::make_pair(engine_id, is_private)) {
      dismissed_.erase(it);
      return true;
    }
  }
  bool known = false;
  for (DownloadRecord& r : records_) {
    if (r.state == DownloadRecord::State::kRunning && r.engine_id == engine_id &&
        r.is_private == is_private) {
      r.state = ok ? DownloadRecord::State::kDone : DownloadRecord::State::kFailed;
      r.finished = now;
      r.received = bytes;
      if (ok) r.total = bytes;
      r.engine_id = 0;
      known = true;
      break;
    }
  }
  // Refused, or cancelled before it had a file: it was never on the list.
  if (!known && !ok && path.empty()) return false;
  if (!known) {
    DownloadRecord r;
    r.id = NewUuid();
    r.path = path;
    r.name = FileNameOf(path);
    r.state = ok ? DownloadRecord::State::kDone : DownloadRecord::State::kFailed;
    r.received = bytes;
    r.total = ok ? bytes : 0;
    r.started = r.finished = now;
    r.is_private = is_private;
    records_.insert(records_.begin(), r);
  }
  Trim();
  return known;
}

void DownloadList::Trim() {
  size_t finished = 0;
  for (auto it = records_.begin(); it != records_.end();) {
    if (it->state != DownloadRecord::State::kRunning && ++finished > kListedDownloads) {
      it = records_.erase(it);
    } else {
      ++it;
    }
  }
}

const DownloadRecord* DownloadList::Find(const std::string& id) const {
  for (const DownloadRecord& r : records_) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

std::vector<DownloadRecord> DownloadList::Visible(bool is_private) const {
  std::vector<DownloadRecord> out;
  for (const DownloadRecord& r : records_) {
    if (r.is_private == is_private) out.push_back(r);
  }
  return out;
}

bool DownloadList::Remove(const std::string& id) {
  for (auto it = records_.begin(); it != records_.end(); ++it) {
    if (it->id == id) {
      if (it->state == DownloadRecord::State::kRunning) {
        dismissed_.emplace_back(it->engine_id, it->is_private);
      }
      records_.erase(it);
      return true;
    }
  }
  return false;
}

size_t DownloadList::ClearFinished(int64_t since) {
  size_t removed = 0;
  for (auto it = records_.begin(); it != records_.end();) {
    if (!it->is_private && it->state != DownloadRecord::State::kRunning &&
        (since <= 0 || it->finished >= since)) {
      it = records_.erase(it);
      removed++;
    } else {
      ++it;
    }
  }
  return removed;
}

void DownloadList::PurgePrivate() {
  records_.erase(std::remove_if(records_.begin(), records_.end(),
                                [](const DownloadRecord& r) { return r.is_private; }),
                 records_.end());
}

bool DownloadList::HasPrivate() const {
  for (const DownloadRecord& r : records_) {
    if (r.is_private) return true;
  }
  return false;
}

std::vector<SavedDownload> DownloadList::ForSave() const {
  std::vector<SavedDownload> out;
  for (const DownloadRecord& r : records_) {
    if (out.size() >= kSavedDownloads) break;
    if (r.is_private || r.state != DownloadRecord::State::kDone) continue;
    SavedDownload s;
    s.path = r.path;
    s.bytes = r.received;
    s.finished = r.finished ? r.finished : r.started;
    out.push_back(std::move(s));
  }
  return out;
}

int DownloadList::RunningCount(bool is_private, const std::set<uint32_t>* skip) const {
  int n = 0;
  for (const DownloadRecord& r : records_) {
    if (skip && skip->count(r.engine_id)) continue;
    if (r.is_private == is_private && r.state == DownloadRecord::State::kRunning) n++;
  }
  return n;
}

double DownloadList::RunningFraction(bool is_private, const std::set<uint32_t>* skip) const {
  int64_t received = 0, total = 0;
  for (const DownloadRecord& r : records_) {
    if (skip && skip->count(r.engine_id)) continue;
    if (r.is_private == is_private && r.state == DownloadRecord::State::kRunning &&
        r.total > 0) {
      received += std::min(r.received, r.total);
      total += r.total;
    }
  }
  return total > 0 ? static_cast<double>(received) / static_cast<double>(total) : -1;
}

bool LoadDownloadsFile(const std::string& profile_dir, DownloadList* list) {
  const std::string path = JoinPath(profile_dir, "downloads.json");
  list->LoadSaved({});
  if (!FileExists(path)) return true;
  std::string text, error;
  std::vector<SavedDownload> saved;
  if (!ReadFileUtf8Path(path, &text) || !DecodeDownloads(text, &saved, &error)) {
    return false;
  }
  list->LoadSaved(saved);
  return true;
}

bool SaveDownloadsFile(const std::string& profile_dir, const DownloadList& list) {
  return WriteFileAtomic(JoinPath(profile_dir, "downloads.json"),
                         EncodeDownloads(list.ForSave()));
}

}  // namespace birch::core
