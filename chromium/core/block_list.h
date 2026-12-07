// Birch's built-in block list for the storage contexts uBlock Origin Lite
// doesn't run in (private windows: Chromium runs no extension off the
// record unless allowed; spec S7 says built-in lists always cover them).
// Built from uBOL's own bundled declarativeNetRequest rule files (read, never
// changed): the domains of its plain block rules (a requestDomains condition
// and nothing else) minus the domains of its plain allow rules. Rules with
// any other condition (paths, initiators, resource types, headers) are left
// out, so this is a subset of uBOL's network blocking, never more.
#ifndef BIRCH_CORE_BLOCK_LIST_H_
#define BIRCH_CORE_BLOCK_LIST_H_

#include <string>
#include <unordered_set>
#include <vector>

namespace birch::core {

struct BlockList {
  std::unordered_set<std::string> domains;  // lowercase, no leading dot
  int files_read = 0;
};

// Adds one rule file's (JSON array of DNR rules) plain block and allow
// domains to |block| and |allow|. False when |text| isn't such an array.
bool CollectDnrDomains(const std::string& text,
                       std::unordered_set<std::string>* block,
                       std::unordered_set<std::string>* allow);

// The paths of a manifest's rule files that are on by default.
std::vector<std::string> DefaultRuleFiles(const std::string& manifest_text);
// The path of a single manifest rule_resource by id (e.g. "annoyances-cookies").
std::string RuleFileById(const std::string& manifest_text, const std::string& id);

// True when |host| or any parent domain of it is in |list| (label
// boundaries only: "ad.example.com" matches "example.com", "badexample.com"
// doesn't).
bool BlockListHas(const BlockList& list, const std::string& host);

}  // namespace birch::core

#endif  // BIRCH_CORE_BLOCK_LIST_H_
