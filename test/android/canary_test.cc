#include <gtest/gtest.h>

namespace {

TEST(AndroidCanaryTest, FailsOnPurpose) {
  ADD_FAILURE() << "The failure drill expects this test to fail.";
}

}  // namespace
