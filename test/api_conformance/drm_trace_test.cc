#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "drm_session_harness.h"
#include "event_trace.h"
#include "gtest/gtest.h"

namespace umbra::player::conformance {
namespace {

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream stream(path);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::vector<std::filesystem::path> DrmTraceFiles() {
  std::vector<std::filesystem::path> files;
  for (const auto& entry :
       std::filesystem::directory_iterator(LUX_DRM_TRACE_DIRECTORY)) {
    if (entry.path().extension() == ".trace") {
      files.push_back(entry.path());
    }
  }
  std::ranges::sort(files);
  return files;
}

std::string ParameterName(
    const ::testing::TestParamInfo<std::filesystem::path>& info) {
  std::string name = info.param.stem().string();
  std::ranges::replace(name, '-', '_');
  return name;
}

TraceStep Step(std::string action, std::vector<std::string> arguments = {}) {
  return {.action = std::move(action),
          .arguments = std::move(arguments),
          .expected = {}};
}

class DrmTraceReplayTest
    : public ::testing::TestWithParam<std::filesystem::path> {};

TEST_P(DrmTraceReplayTest, ReplaysWithTheClearKeyBackend) {
  EventTrace trace;
  std::string error;
  ASSERT_TRUE(ParseEventTrace(ReadFile(GetParam()), trace, error)) << error;
  EXPECT_EQ(trace.name, GetParam().stem().string());
  DrmSessionHarness harness;
  size_t index = 0;
  for (const TraceStep& step : trace.steps) {
    ++index;
    ASSERT_TRUE(harness.RunStep(step, error)) << error;
    std::vector<std::string> actual = harness.Pull();
    for (const std::string& ignored : trace.ignored) {
      std::erase(actual, ignored);
    }
    EXPECT_EQ(CompareEventSequences(step.expected, actual), "")
        << trace.name << " step " << index << " (" << step.action << ")";
  }
}

INSTANTIATE_TEST_SUITE_P(DrmTraces, DrmTraceReplayTest,
                         ::testing::ValuesIn(DrmTraceFiles()), ParameterName);

TEST(DrmTraceTest, EveryDrmTraceCitesTheEmeSpecification) {
  const std::vector<std::filesystem::path> files = DrmTraceFiles();
  EXPECT_GE(files.size(), 5U);
  for (const auto& path : files) {
    EventTrace trace;
    std::string error;
    ASSERT_TRUE(ParseEventTrace(ReadFile(path), trace, error)) << error;
    EXPECT_TRUE(trace.provenance.rfind("eme-spec ", 0) == 0) << path;
  }
}

TEST(DrmTraceTest, UnknownStepsAndKeysAreErrors) {
  DrmSessionHarness harness;
  std::string error;
  EXPECT_FALSE(harness.RunStep(Step("bogus"), error));
  EXPECT_FALSE(harness.RunStep(Step("create_session"), error));
  ASSERT_TRUE(
      harness.RunStep(Step("request_access", {"keyids", "video/mp4"}), error));
  ASSERT_TRUE(harness.RunStep(Step("create_session"), error));
  EXPECT_FALSE(
      harness.RunStep(Step("generate_request", {"keyids", "Z"}), error));
  EXPECT_FALSE(harness.RunStep(Step("generate_request", {"webm", "A"}), error));
  EXPECT_FALSE(harness.RunStep(Step("update", {"other"}), error));
}

}
}
