// SPDX-License-Identifier: MPL-2.0
// With PLUM_VERIFY_LAYOUT=1 (set for ctest runs), every layout the UiSystem reuses is
// compared with a fresh one. A difference means a change the layout cache did not notice:
// this environment fails the run when any test caused one.
#include <gtest/gtest.h>

#include "plum/ecs/layout.hpp"

namespace {

class LayoutVerifyEnvironment : public ::testing::Environment {
 public:
  void TearDown() override {
    EXPECT_EQ(plum::layoutMismatchesInProcess(), 0U)
        << "a reused layout differed from a fresh one (see 'layout cache: stale' above)";
  }
};

[[maybe_unused]] const auto* const kRegistered =
    ::testing::AddGlobalTestEnvironment(new LayoutVerifyEnvironment);  // NOLINT: gtest owns it

}  // namespace
