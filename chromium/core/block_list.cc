#include "core/block_list.h"

#include "core/json.h"

namespace birch::core {

namespace {

std::string LowerAscii(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

}  // namespace

bool CollectDnrDomains(const std::string& text,
                       std::unordered_set<std::string>* block,
                       std::unordered_set<std::string>* allow) {
  Json rules;
  if (!ParseJson(text, &rules) || !rules.is_array()) {
    return false;
  }
  for (const Json& rule : rules) {
    if (!rule.is_object() || !rule.contains("action") ||
        !rule.contains("condition")) {
      continue;
    }
    const Json& action = rule["action"];
    const Json& condition = rule["condition"];
    if (!action.is_object() || !condition.is_object() ||
        condition.size() != 1 || !condition.contains("requestDomains") ||
        !action.contains("type") || !action["type"].is_string()) {
      continue;
    }
    std::string type = action["type"].get<std::string>();
    std::unordered_set<std::string>* into =
        type == "block" ? block
        : (type == "allow" || type == "allowAllRequests") ? allow
                                                          : nullptr;
    const Json& domains = condition["requestDomains"];
    if (!into || !domains.is_array()) {
      continue;
    }
    for (const Json& d : domains) {
      if (d.is_string() && !d.get<std::string>().empty()) {
        into->insert(LowerAscii(d.get<std::string>()));
      }
    }
  }
  return true;
}

std::vector<std::string> DefaultRuleFiles(const std::string& manifest_text) {
  std::vector<std::string> out;
  Json m;
  if (!ParseJson(manifest_text, &m) || !m.is_object() ||
      !m.contains("declarative_net_request")) {
    return out;
  }
  const Json& dnr = m["declarative_net_request"];
  if (!dnr.is_object() || !dnr.contains("rule_resources") ||
      !dnr["rule_resources"].is_array()) {
    return out;
  }
  for (const Json& r : dnr["rule_resources"]) {
    if (r.is_object() && r.contains("enabled") && r["enabled"].is_boolean() &&
        r["enabled"].get<bool>() && r.contains("path") &&
        r["path"].is_string()) {
      std::string path = r["path"].get<std::string>();
      // Relative to the extension: "/rulesets/main/x.json" only, no "..".
      if (path.find("..") == std::string::npos) {
        out.push_back(path);
      }
    }
  }
  return out;
}

std::string RuleFileById(const std::string& manifest_text, const std::string& id) {
  Json m;
  if (!ParseJson(manifest_text, &m) || !m.is_object() ||
      !m.contains("declarative_net_request")) {
    return {};
  }
  const Json& dnr = m["declarative_net_request"];
  if (!dnr.is_object() || !dnr.contains("rule_resources") ||
      !dnr["rule_resources"].is_array()) {
    return {};
  }
  for (const Json& r : dnr["rule_resources"]) {
    if (r.is_object() && r.contains("id") && r["id"].is_string() &&
        r["id"].get<std::string>() == id && r.contains("path") &&
        r["path"].is_string()) {
      std::string path = r["path"].get<std::string>();
      if (path.find("..") == std::string::npos) {
        return path;
      }
    }
  }
  return {};
}

bool BlockListHas(const BlockList& list, const std::string& host) {
  std::string h = LowerAscii(host);
  while (!h.empty() && h.back() == '.') h.pop_back();
  for (size_t pos = 0; !h.empty();) {
    if (list.domains.count(h.substr(pos))) {
      return true;
    }
    size_t dot = h.find('.', pos);
    if (dot == std::string::npos) {
      return false;
    }
    pos = dot + 1;
  }
  return false;
}

}  // namespace birch::core
