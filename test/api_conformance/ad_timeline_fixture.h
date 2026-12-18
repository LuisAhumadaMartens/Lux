#ifndef TEST_API_CONFORMANCE_AD_TIMELINE_FIXTURE_H_
#define TEST_API_CONFORMANCE_AD_TIMELINE_FIXTURE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace umbra::player::conformance {

enum class AdTimelineModel {
  kStitched,
  kStitchedLive,
  kServerGuided,
  kClientSide
};

struct AdTimelineBreak {
  std::string id;
  double start = 0.0;
  double content_start = 0.0;
  double duration = 0.0;
  std::optional<double> resume_offset;
};

struct AdTimelineExpectedBreak {
  std::string id;
  double start = 0.0;
  double end = 0.0;
  double content_start = 0.0;
  double content_resume = 0.0;
};

struct AdTimelineExpectedSeek {
  double target = 0.0;
  double current_time = 0.0;
  double content_time = 0.0;
};

struct AdTimelineFixture {
  std::string name;
  std::string provenance;
  AdTimelineModel model = AdTimelineModel::kStitched;
  std::vector<AdTimelineBreak> breaks;
  std::vector<AdTimelineExpectedBreak> expected_breaks;
  std::vector<AdTimelineExpectedSeek> expected_seeks;
};

bool ParseAdTimelineFixture(std::string_view text, AdTimelineFixture& fixture,
                            std::string& error);

}

#endif
