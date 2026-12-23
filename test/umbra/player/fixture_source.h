#ifndef TEST_UMBRA_PLAYER_FIXTURE_SOURCE_H_
#define TEST_UMBRA_PLAYER_FIXTURE_SOURCE_H_

#include <cstdint>

#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/sample_source.h"

namespace umbra::player::test {

inline constexpr uint32_t kVideoTrack = 7;
inline constexpr uint32_t kAudioTrack = 8;

base::ErrorDetail DetailFor(base::ErrorCode code);
pipeline::SourceDescription FixtureSourceDescription(int64_t duration_ms);

}

#endif
