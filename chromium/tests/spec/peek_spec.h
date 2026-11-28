// spec/fixtures/peek.json against core/peek, plus a few extra checks the
// fixture has no case for (prompt 8 part 2, agent 8 cx-peek-split-library).
#ifndef BIRCH_TESTS_SPEC_PEEK_SPEC_H_
#define BIRCH_TESTS_SPEC_PEEK_SPEC_H_

#include <vector>

#include "tests/spec/commandbar_spec.h"

namespace birch::core::spec {

std::vector<CaseOut> RunPeek(const Json& doc);

}  // namespace birch::core::spec

#endif  // BIRCH_TESTS_SPEC_PEEK_SPEC_H_
