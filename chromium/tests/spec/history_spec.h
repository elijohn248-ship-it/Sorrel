// spec/fixtures/history-behaviour.json (History list, search, top host
// match, merge, record, removal, cap) against core/history, plus the extra
// checks for the downloads list and the Library's grouping that have no
// fixture. Wave 3, agent 8 (cx-peek-split-library).
#ifndef BIRCH_TESTS_SPEC_HISTORY_SPEC_H_
#define BIRCH_TESTS_SPEC_HISTORY_SPEC_H_

#include <vector>

#include "tests/spec/commandbar_spec.h"

namespace birch::core::spec {

std::vector<CaseOut> RunHistoryBehaviour(const Json& doc);

}  // namespace birch::core::spec

#endif  // BIRCH_TESTS_SPEC_HISTORY_SPEC_H_
