#include <csignal>

#include "gtest/gtest.h"
#include "interrupt.h"

namespace lux::cli {
namespace {

using Handler = void (*)(int);

class InterruptTest : public testing::Test {
 protected:
  void SetUp() override {
    interrupt_ = std::signal(SIGINT, SIG_DFL);
    terminate_ = std::signal(SIGTERM, SIG_DFL);
  }
  void TearDown() override {
    static_cast<void>(std::signal(SIGINT, interrupt_));
    static_cast<void>(std::signal(SIGTERM, terminate_));
    ReceivedInterrupt().store(0);
  }

 private:
  Handler interrupt_ = SIG_DFL;
  Handler terminate_ = SIG_DFL;
};

Handler Disposition(int number) {
  const Handler current = std::signal(number, SIG_DFL);
  static_cast<void>(std::signal(number, current));
  return current;
}

TEST_F(InterruptTest, RecordsASignalAndLeavesTheNextOneToEndTheProcess) {
  for (const int number : {SIGINT, SIGTERM}) {
    CatchInterrupts();
    EXPECT_FALSE(Interrupted());
    ASSERT_EQ(std::raise(number), 0);
    EXPECT_TRUE(Interrupted());
    EXPECT_EQ(ReceivedInterrupt().load(), number);
    EXPECT_EQ(Disposition(number), SIG_DFL);
  }
}

TEST_F(InterruptTest, KeepsASignalTheParentProcessIgnoresIgnored) {
  static_cast<void>(std::signal(SIGINT, SIG_IGN));
  CatchInterrupts();
  EXPECT_EQ(Disposition(SIGINT), SIG_IGN);
  EXPECT_NE(Disposition(SIGTERM), SIG_DFL);
}

TEST_F(InterruptTest, ReturnsTheExitCodeWhenNothingInterrupted) {
  CatchInterrupts();
  EXPECT_EQ(ExitAfterInterrupt(3), 3);
}

}
}
