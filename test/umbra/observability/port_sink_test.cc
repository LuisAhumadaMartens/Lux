#include "umbra/observability/port_sink.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/callback_dispatcher.h"
#include "penumbra/interface/log_sink.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/task_runner.h"
#include "umbra/observability/category.h"
#include "umbra/observability/log.h"

namespace umbra::observability {
namespace {

class RecordingPort final : public penumbra::LogSink {
 public:
  absl::Status Log(penumbra::LogLevel level,
                   std::string_view redacted_message) override {
    levels.push_back(level);
    lines.emplace_back(redacted_message);
    return reject ? absl::UnavailableError("rejected") : absl::OkStatus();
  }

  std::vector<penumbra::LogLevel> levels;
  std::vector<std::string> lines;
  bool reject = false;
};

class QueuedRunner final : public penumbra::ControlTaskRunner {
 public:
  absl::Status PostTask(Task task, absl::Duration delay) override {
    static_cast<void>(delay);
    if (reject) {
      return absl::UnavailableError("shut down");
    }
    tasks.push_back(std::move(task));
    return absl::OkStatus();
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return true;
  }

  void RunAll() {
    for (Task& task : tasks) {
      std::move(task)();
    }
    tasks.clear();
  }

  std::vector<Task> tasks;
  bool reject = false;
};

class PortSinkTest : public ::testing::Test {
 protected:
  void SetUp() override {
    SetSink(std::make_shared<PortSink>(port_));
    SetLogLevel(Level::kVerbose);
    SetLogCategoryMask(kAllCategories);
  }

  void TearDown() override {
    SetSink(nullptr);
    SetLogLevel(Level::kInfo);
  }

  std::shared_ptr<RecordingPort> port_ = std::make_shared<RecordingPort>();
};

TEST_F(PortSinkTest, FormatsOneRedactedLineAndMapsTheSeverity) {
  LUX_LOG(kNet, kError)
          .Field("throughput_bps", 2'500'000)
          .Field("note", "two words")
          .Field("ok", false)
      << "request failed";
  ASSERT_EQ(port_->lines.size(), 1U);
  EXPECT_EQ(port_->lines[0],
            "[net] request failed throughput_bps=2500000 note=\"two words\" "
            "ok=false");
  EXPECT_EQ(port_->levels[0], penumbra::LogLevel::kError);
}

TEST_F(PortSinkTest, EscapesLineBreaksInMessagesAndStringFields) {
  LUX_LOG(kNet, kError).Field("details", "first\nsecond\rthird")
      << "request\nforged\rline";
  ASSERT_EQ(port_->lines.size(), 1U);
  EXPECT_EQ(port_->lines[0],
            "[net] request\\nforged\\rline "
            "details=\"first\\nsecond\\rthird\"");
  EXPECT_EQ(port_->lines[0].find_first_of("\r\n"), std::string::npos);
}

TEST_F(PortSinkTest, EverySeverityMapsToThePortLevel) {
  LUX_LOG(kPort, kError) << "e";
  LUX_LOG(kPort, kWarning) << "w";
  LUX_LOG(kPort, kInfo) << "i";
  EXPECT_EQ(port_->levels,
            (std::vector<penumbra::LogLevel>{penumbra::LogLevel::kError,
                                             penumbra::LogLevel::kWarning,
                                             penumbra::LogLevel::kInfo}));
}

TEST_F(PortSinkTest, CountsMessagesTheSinkRejects) {
  auto sink = std::make_shared<PortSink>(port_);
  SetSink(sink);
  port_->reject = true;
  LUX_LOG(kPort, kError) << "dropped";
  EXPECT_EQ(sink->Rejected(), 1U);
}

TEST_F(PortSinkTest, ARecordLoggedInsideAPortCallbackReachesThePortLater) {
  auto runner = std::make_shared<QueuedRunner>();
  auto sink = std::make_shared<PortSink>(port_, runner);
  SetSink(sink);
  {
    const penumbra::CallbackScope callback;
    LUX_LOG(kPort, kWarning) << "from a callback";
  }
  EXPECT_TRUE(port_->lines.empty());
  runner->RunAll();
  EXPECT_EQ(port_->lines, std::vector<std::string>{"[port] from a callback"});
  EXPECT_EQ(sink->Rejected(), 0U);
  LUX_LOG(kPort, kWarning) << "outside";
  EXPECT_TRUE(runner->tasks.empty());
  EXPECT_EQ(port_->lines.size(), 2U);
}

TEST_F(PortSinkTest, CountsDeferredRecordsThatCannotBeDelivered) {
  auto runner = std::make_shared<QueuedRunner>();
  auto sink = std::make_shared<PortSink>(port_, runner);
  SetSink(sink);
  const penumbra::CallbackScope callback;
  LUX_LOG(kPort, kWarning) << "port released first";
  port_.reset();
  runner->RunAll();
  EXPECT_EQ(sink->Rejected(), 1U);
  runner->reject = true;
  LUX_LOG(kPort, kWarning) << "runner shut down";
  EXPECT_EQ(sink->Rejected(), 2U);
}

TEST_F(PortSinkTest, ADeferredRecordIsNotWrittenAfterTheSinkIsGone) {
  auto runner = std::make_shared<QueuedRunner>();
  SetSink(std::make_shared<PortSink>(port_, runner));
  {
    const penumbra::CallbackScope callback;
    LUX_LOG(kPort, kWarning) << "queued";
  }
  SetSink(nullptr);
  runner->RunAll();
  EXPECT_TRUE(port_->lines.empty());
}

}
}
