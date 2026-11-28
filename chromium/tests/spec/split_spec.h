// spec/fixtures/split-view.json against core/store: one sequence of cases run
// in order on a real Store (prompt 8 part 3, cx-peek-split-library).
#ifndef BIRCH_TESTS_SPEC_SPLIT_SPEC_H_
#define BIRCH_TESTS_SPEC_SPLIT_SPEC_H_

#include <vector>

#include "tests/spec/commandbar_spec.h"

namespace birch::core::spec {

std::vector<CaseOut> RunSplitView(const Json& doc);

}  // namespace birch::core::spec

#endif  // BIRCH_TESTS_SPEC_SPLIT_SPEC_H_
