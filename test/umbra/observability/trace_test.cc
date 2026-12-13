#include "umbra/observability/trace.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/observability/category.h"

namespace umbra::observability {
namespace {

class TraceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ClearTrace();
    SetTraceCategoryMask(0);
  }

  void TearDown() override {
    SetTraceCategoryMask(0);
    ClearTrace();
  }
};

int Evaluate(int& counter) { return ++counter; }

TEST_F(TraceTest, NothingIsRecordedWhileEveryCategoryIsDisabled) {
  int evaluations = 0;
  {
    LUX_TRACE(kNet, "disabled_scope");
    LUX_TRACE_INSTANT(kNet, "disabled_instant");
    LUX_TRACE_COUNTER(kNet, "disabled_counter", Evaluate(evaluations));
  }
  EXPECT_TRUE(DumpTrace().empty());
  EXPECT_EQ(evaluations, 0);
}

TEST_F(TraceTest, ScopesInstantsAndCountersAreRecordedInOrder) {
  SetTraceCategoryMask(CategoryBit(Category::kDecode) |
                       CategoryBit(Category::kBuffer));
  {
    LUX_TRACE(kDecode, "decode_sample");
    LUX_TRACE_COUNTER(kBuffer, "buffer_ms", 1234);
    LUX_TRACE_INSTANT(kDecode, "keyframe");
    LUX_TRACE(kNet, "other_category");
  }
  const auto events = DumpTrace();
  ASSERT_EQ(events.size(), 4U);
  EXPECT_EQ(events[0].phase, TracePhase::kBegin);
  EXPECT_STREQ(events[0].name, "decode_sample");
  EXPECT_EQ(events[0].category, Category::kDecode);
  EXPECT_EQ(events[1].phase, TracePhase::kCounter);
  EXPECT_EQ(events[1].value, 1234);
  EXPECT_EQ(events[1].category, Category::kBuffer);
  EXPECT_EQ(events[2].phase, TracePhase::kInstant);
  EXPECT_EQ(events[3].phase, TracePhase::kEnd);
  EXPECT_STREQ(events[3].name, "decode_sample");
  for (std::size_t i = 1; i < events.size(); ++i) {
    EXPECT_LE(events[i - 1].timestamp_ns, events[i].timestamp_ns);
    EXPECT_EQ(events[i].thread, events[0].thread);
  }
}

TEST_F(TraceTest, CounterValueIsOnlyEvaluatedForEnabledCategories) {
  int evaluations = 0;
  LUX_TRACE_COUNTER(kAudio, "samples", Evaluate(evaluations));
  EXPECT_EQ(evaluations, 0);
  SetTraceCategoryMask(CategoryBit(Category::kAudio));
  LUX_TRACE_COUNTER(kAudio, "samples", Evaluate(evaluations));
  EXPECT_EQ(evaluations, 1);
  EXPECT_EQ(DumpTrace().back().value, 1);
}

TEST_F(TraceTest, TheRingIsBoundedAndKeepsTheNewestEvents) {
  SetTraceCategoryMask(CategoryBit(Category::kRender));
  const auto total = static_cast<std::int64_t>(kTraceRingCapacity) + 100;
  for (std::int64_t i = 0; i < total; ++i) {
    LUX_TRACE_COUNTER(kRender, "frame", i);
  }
  const auto events = DumpTrace();
  ASSERT_EQ(events.size(), kTraceRingCapacity);
  EXPECT_EQ(events.front().value,
            total - static_cast<std::int64_t>(kTraceRingCapacity));
  EXPECT_EQ(events.back().value, total - 1);
}

TEST_F(TraceTest, ConcurrentWritersAndDumpsStayConsistent) {
  constexpr std::size_t kWriters = 4;
  SetTraceCategoryMask(kAllCategories);
  std::vector<std::thread> threads;
  threads.reserve(kWriters);
  for (std::size_t t = 0; t < kWriters; ++t) {
    threads.emplace_back([] {
      for (int i = 0; i < 5000; ++i) {
        LUX_TRACE(kPlayer, "writer_scope");
        LUX_TRACE_COUNTER(kPlayer, "writer_counter", i);
      }
    });
  }
  for (int i = 0; i < 20; ++i) {
    for (const TraceEvent& event : DumpTrace()) {
      ASSERT_NE(event.name, nullptr);
      EXPECT_TRUE(std::strcmp(event.name, "writer_scope") == 0 ||
                  std::strcmp(event.name, "writer_counter") == 0);
    }
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
  const std::size_t dumped = DumpTrace().size();
  EXPECT_LE(dumped, kTraceRingCapacity);
  EXPECT_GE(dumped, kTraceRingCapacity - kWriters);
}

TEST_F(TraceTest, DumpOnDemandFormatsReadableLines) {
  SetTraceCategoryMask(CategoryBit(Category::kAbr));
  LUX_TRACE_COUNTER(kAbr, "throughput_bps", 5000);
  LUX_TRACE_INSTANT(kAbr, "switch");
  const std::string text = FormatTrace(DumpTrace());
  EXPECT_NE(text.find(" C abr throughput_bps 5000\n"), std::string::npos);
  EXPECT_NE(text.find(" I abr switch\n"), std::string::npos);
  ClearTrace();
  EXPECT_TRUE(DumpTrace().empty());
}

TEST_F(TraceTest, FlowEventsCarryTheirIdentifierThroughEveryPhase) {
  SetTraceCategoryMask(CategoryBit(Category::kDemux) |
                       CategoryBit(Category::kRender));
  LUX_TRACE_FLOW_BEGIN(kDemux, "sample", 77);
  LUX_TRACE_FLOW_STEP(kDemux, "sample", 77);
  LUX_TRACE_FLOW_END(kRender, "sample", 77);
  LUX_TRACE_FLOW_BEGIN(kNet, "ignored", 1);
  const auto events = DumpTrace();
  ASSERT_EQ(events.size(), 3U);
  EXPECT_EQ(events[0].phase, TracePhase::kFlowBegin);
  EXPECT_EQ(events[1].phase, TracePhase::kFlowStep);
  EXPECT_EQ(events[2].phase, TracePhase::kFlowEnd);
  for (const TraceEvent& event : events) {
    EXPECT_EQ(event.value, 77);
  }
  const std::string text = FormatTrace(events);
  EXPECT_NE(text.find(" S demux sample 77\n"), std::string::npos);
  EXPECT_NE(text.find(" F render sample 77\n"), std::string::npos);
}

TEST_F(TraceTest, JsonExportUsesTheTraceEventFormat) {
  SetTraceCategoryMask(kAllCategories);
  {
    LUX_TRACE(kNet, "fetch");
    LUX_TRACE_COUNTER(kBuffer, "buffer_ms", 1500);
    LUX_TRACE_INSTANT(kPlayer, "seek");
    LUX_TRACE_FLOW_BEGIN(kDemux, "sample", 9);
    LUX_TRACE_FLOW_END(kRender, "sample", 9);
  }
  const std::string json = FormatTraceJson(DumpTrace(), 4242);
  EXPECT_EQ(json.rfind("{\"traceEvents\":[", 0), 0U);
  EXPECT_NE(json.find("\"name\":\"fetch\",\"cat\":\"net\",\"ph\":\"B\""),
            std::string::npos);
  EXPECT_NE(json.find("\"ph\":\"E\""), std::string::npos);
  EXPECT_NE(json.find("\"ph\":\"C\""), std::string::npos);
  EXPECT_NE(json.find("\"args\":{\"value\":1500}"), std::string::npos);
  EXPECT_NE(json.find("\"ph\":\"i\""), std::string::npos);
  EXPECT_NE(json.find("\"s\":\"t\""), std::string::npos);
  EXPECT_NE(json.find("\"ph\":\"s\""), std::string::npos);
  EXPECT_NE(json.find("\"ph\":\"f\""), std::string::npos);
  EXPECT_NE(json.find("\"bp\":\"e\",\"id\":9"), std::string::npos);
  EXPECT_NE(json.find("\"pid\":4242"), std::string::npos);
  EXPECT_EQ(json.substr(json.size() - 3), "]}\n");
}

TEST_F(TraceTest, JsonExportPadsFractionsAndEscapesNames) {
  const std::array<TraceEvent, 1> events = {{{.timestamp_ns = 1'000'005,
                                              .thread = 3,
                                              .category = Category::kPort,
                                              .phase = TracePhase::kInstant,
                                              .name = "a\"b\\c\n",
                                              .value = 0}}};
  const std::string json = FormatTraceJson(events, 1);
  EXPECT_NE(json.find("\"name\":\"a\\\"b\\\\c\\u000a\""), std::string::npos);
  EXPECT_NE(json.find("\"ts\":1000.005,"), std::string::npos);
  EXPECT_EQ(FormatTraceJson({}, 1), "{\"traceEvents\":[]}\n");
}

}
}
