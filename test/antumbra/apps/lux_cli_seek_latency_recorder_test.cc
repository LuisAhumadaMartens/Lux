#include <sstream>

#include "gtest/gtest.h"
#include "seek_latency_recorder.h"

namespace lux::cli {
namespace {

TEST(SeekLatencyRecorderTest, StartsEmptyAndPrintsNothing) {
  const SeekLatencyRecorder recorder;
  EXPECT_EQ(recorder.Count(), 0U);
  EXPECT_FALSE(recorder.Pending());
  EXPECT_DOUBLE_EQ(recorder.AverageMs(), 0.0);
  std::ostringstream output;
  recorder.Print(output);
  EXPECT_TRUE(output.str().empty());
}

TEST(SeekLatencyRecorderTest, MeasuresFromTheRequestToTheCompletion) {
  SeekLatencyRecorder recorder;
  recorder.Begin(1'000'000);
  EXPECT_TRUE(recorder.Pending());
  recorder.End(1'040'000);
  EXPECT_FALSE(recorder.Pending());
  EXPECT_EQ(recorder.Count(), 1U);
  EXPECT_DOUBLE_EQ(recorder.AverageMs(), 40.0);
  EXPECT_DOUBLE_EQ(recorder.MaxMs(), 40.0);
}

TEST(SeekLatencyRecorderTest, AveragesSeveralSeeksAndKeepsTheSlowest) {
  SeekLatencyRecorder recorder;
  recorder.Begin(0);
  recorder.End(20'000);
  recorder.Begin(100'000);
  recorder.End(160'000);
  recorder.Begin(200'000);
  recorder.End(220'000);
  EXPECT_EQ(recorder.Count(), 3U);
  EXPECT_DOUBLE_EQ(recorder.AverageMs(), 100.0 / 3.0);
  EXPECT_DOUBLE_EQ(recorder.MaxMs(), 60.0);
}

TEST(SeekLatencyRecorderTest, ASeekIssuedDuringASeekKeepsTheFirstStart) {
  SeekLatencyRecorder recorder;
  recorder.Begin(0);
  recorder.Begin(30'000);
  recorder.End(50'000);
  EXPECT_EQ(recorder.Count(), 1U);
  EXPECT_DOUBLE_EQ(recorder.AverageMs(), 50.0);
}

TEST(SeekLatencyRecorderTest, ACompletionWithoutARequestIsIgnored) {
  SeekLatencyRecorder recorder;
  recorder.End(10'000);
  EXPECT_EQ(recorder.Count(), 0U);
}

TEST(SeekLatencyRecorderTest, AClockStepBackwardsCountsAsZero) {
  SeekLatencyRecorder recorder;
  recorder.Begin(10'000);
  recorder.End(5'000);
  EXPECT_EQ(recorder.Count(), 1U);
  EXPECT_DOUBLE_EQ(recorder.MaxMs(), 0.0);
}

TEST(SeekLatencyRecorderTest, PrintsThreeLinesAndKeepsStreamFormat) {
  SeekLatencyRecorder recorder;
  recorder.Begin(0);
  recorder.End(25'000);
  recorder.Begin(100'000);
  recorder.End(175'000);
  std::ostringstream output;
  recorder.Print(output);
  EXPECT_EQ(output.str(),
            "seek_count=2\n"
            "average_seek_latency_ms=50.000\n"
            "max_seek_latency_ms=75.000\n");
  output << 0.5;
  EXPECT_EQ(output.str().substr(output.str().size() - 3), "0.5");
}

}
}
