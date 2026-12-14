#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/reference_player/media_clock.h"
#include "penumbra/reference_player/video_cadence.h"
#include "penumbra/reference_player/video_frame_selector.h"

namespace penumbra {
namespace {

constexpr int64_t kRunMicros = 60'000'000;
constexpr double kResampleMaxChange = 0.01;

enum class SyncMode { kAudio, kDisplayResample };

struct CadenceCase {
  Rational frame_rate;
  int64_t refresh_hz;
  int32_t rate_percent;
  SyncMode mode;
};

struct CadenceResult {
  bool display_resample = false;
  double resample_ratio = 1.0;
  uint64_t frames_due = 0;
  uint64_t frames_shown = 0;
  uint64_t dropped = 0;
  uint64_t cadence_breaks = 0;
  std::vector<uint32_t> cadence;
  uint32_t shortest_hold = 0;
  uint32_t longest_hold = 0;
};

double Value(Rational value) {
  return static_cast<double>(value.numerator()) /
         static_cast<double>(value.denominator());
}

std::optional<double> DisplayResampleRatio(Rational frame_rate,
                                           int64_t refresh_hz, double rate) {
  const double content = Value(frame_rate) * rate;
  const double refreshes_per_frame = static_cast<double>(refresh_hz) / content;
  double best = 1.0;
  double best_change = kResampleMaxChange;
  bool found = false;
  for (int64_t frames = 1; frames <= 5; ++frames) {
    const int64_t refreshes =
        std::llround(refreshes_per_frame * static_cast<double>(frames));
    if (refreshes <= 0) {
      continue;
    }
    const double fitted = static_cast<double>(refresh_hz) *
                          static_cast<double>(frames) /
                          static_cast<double>(refreshes);
    const double ratio = fitted / content;
    const double change = std::abs(ratio - 1.0);
    if (change <= best_change + 1e-12 && (!found || change < best_change)) {
      best = ratio;
      best_change = change;
      found = true;
    }
  }
  if (!found) {
    return std::nullopt;
  }
  return best;
}

int64_t FrameStartMicros(Rational frame_rate, int64_t index) {
  return (index * 1'000'000 * frame_rate.denominator()) /
         frame_rate.numerator();
}

int64_t VsyncMicros(int64_t refresh_hz, int64_t index) {
  return ((8 * index + 3) * 1'000'000) / (8 * refresh_hz);
}

std::vector<uint32_t> CadenceInForce(double content_fps, int64_t refresh_hz) {
  VideoCadenceEstimator estimator;
  const Rational content =
      *Rational::Create(std::llround(content_fps * 1'000'000.0), 1'000'000);
  const Rational refresh = *Rational::Create(refresh_hz, 1);
  estimator.Observe(content, refresh, 0);
  estimator.Observe(content, refresh, 2'000'000);
  return estimator.Cadence();
}

uint64_t CountBreaks(const std::vector<uint32_t>& holds,
                     const std::vector<uint32_t>& pattern) {
  if (pattern.empty() || holds.size() < 2) {
    return 0;
  }
  uint64_t breaks = 0;
  std::optional<size_t> phase;
  for (size_t index = 1; index + 1 < holds.size(); ++index) {
    const uint32_t hold = holds[index];
    if (phase.has_value() && pattern[*phase] == hold) {
      phase = (*phase + 1) % pattern.size();
      continue;
    }
    if (phase.has_value()) {
      ++breaks;
    }
    const auto match = std::ranges::find(pattern, hold);
    phase = match == pattern.end()
                ? std::nullopt
                : std::optional<size_t>(
                      (static_cast<size_t>(match - pattern.begin()) + 1) %
                      pattern.size());
  }
  return breaks;
}

CadenceResult Simulate(const CadenceCase& test) {
  CadenceResult result;
  const double rate = test.rate_percent / 100.0;
  if (test.mode == SyncMode::kDisplayResample) {
    const std::optional<double> ratio =
        DisplayResampleRatio(test.frame_rate, test.refresh_hz, rate);
    result.display_resample = ratio.has_value();
    result.resample_ratio = ratio.value_or(1.0);
  }
  MediaClock clock;
  clock.Reset(MediaTime::Zero(), 0);
  clock.SetRate(rate, 0);
  clock.SetResampleRatio(result.resample_ratio, 0);
  clock.SetPaused(false, 0);
  VideoFrameSelector selector;
  const TimeDelta frame_duration =
      TimeDelta::FromMicroseconds(FrameStartMicros(test.frame_rate, 1) -
                                  FrameStartMicros(test.frame_rate, 0));
  std::vector<uint32_t> holds;
  int64_t next_frame = 0;
  std::optional<int64_t> shown;
  MediaTime last_media = MediaTime::Zero();
  for (int64_t vsync = 0;; ++vsync) {
    const int64_t now = VsyncMicros(test.refresh_hz, vsync);
    if (now >= kRunMicros) {
      break;
    }
    const MediaTime media = clock.Now(now);
    last_media = media;
    std::array<DecodedVideoFrame, 8> window;
    int64_t index = next_frame;
    for (DecodedVideoFrame& frame : window) {
      frame.presentation_time =
          MediaTime::FromMicroseconds(FrameStartMicros(test.frame_rate, index));
      frame.duration = frame_duration;
      ++index;
    }
    const VideoFrameSelection selection = selector.Select(window, media);
    if (selection.frame_index.has_value()) {
      shown = next_frame + static_cast<int64_t>(*selection.frame_index);
      holds.resize(static_cast<size_t>(*shown) + 1, 0);
      next_frame = *shown + 1;
    }
    if (shown.has_value()) {
      ++holds[static_cast<size_t>(*shown)];
    }
  }
  int64_t due = 0;
  while (FrameStartMicros(test.frame_rate, due) <=
         last_media.InMicroseconds()) {
    ++due;
  }
  result.frames_due = static_cast<uint64_t>(due);
  result.dropped = selector.DroppedFrames();
  std::vector<uint32_t> complete(holds.begin(),
                                 holds.empty() ? holds.end() : holds.end() - 1);
  result.frames_shown = static_cast<uint64_t>(
      std::ranges::count_if(complete, [](uint32_t hold) { return hold > 0; }));
  result.dropped += static_cast<uint64_t>(
      std::ranges::count(complete, static_cast<uint32_t>(0)));
  std::vector<uint32_t> nonzero;
  std::ranges::copy_if(complete, std::back_inserter(nonzero),
                       [](uint32_t hold) { return hold > 0; });
  if (!nonzero.empty()) {
    result.shortest_hold = *std::ranges::min_element(nonzero);
    result.longest_hold = *std::ranges::max_element(nonzero);
  }
  result.cadence = CadenceInForce(
      Value(test.frame_rate) * rate * result.resample_ratio, test.refresh_hz);
  result.cadence_breaks = CountBreaks(complete, result.cadence);
  return result;
}

std::string Name(const CadenceCase& test) {
  return std::to_string(test.frame_rate.numerator()) + "/" +
         std::to_string(test.frame_rate.denominator()) + " fps at " +
         std::to_string(test.refresh_hz) + " Hz, rate " +
         std::to_string(test.rate_percent) + "%, " +
         (test.mode == SyncMode::kAudio ? "audio" : "display_resample");
}

struct Expected {
  bool resampled;
  uint64_t shown;
  uint64_t breaks;
  uint32_t shortest_hold;
  uint32_t longest_hold;
};

struct MatrixRow {
  CadenceCase test;
  Expected expected;
};

constexpr Rational k24 = Rational::Of(24, 1);
constexpr Rational k23976 = Rational::Of(24'000, 1001);
constexpr Rational k25 = Rational::Of(25, 1);

const std::vector<MatrixRow>& Matrix() {
  static const std::vector<MatrixRow> rows = {
      {.test = {.frame_rate = k24,
                .refresh_hz = 60,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1396,
                    .breaks = 315,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 60,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1384,
                    .breaks = 1,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 60,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 60,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 60,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1482,
                    .breaks = 403,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 60,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1482,
                    .breaks = 403,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 120,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1396,
                    .breaks = 331,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 120,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1384,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 120,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 120,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 120,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1483,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 120,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1483,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 144,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1396,
                    .breaks = 201,
                    .shortest_hold = 6,
                    .longest_hold = 7}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 144,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1393,
                    .breaks = 0,
                    .shortest_hold = 6,
                    .longest_hold = 7}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 144,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 6,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 144,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 6,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 144,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1483,
                    .breaks = 372,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k24,
                .refresh_hz = 144,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1489,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 60,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1395,
                    .breaks = 278,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 60,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1384,
                    .breaks = 1,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 60,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1438,
                    .breaks = 7,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 60,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 60,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1481,
                    .breaks = 405,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 60,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1481,
                    .breaks = 405,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 120,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1395,
                    .breaks = 388,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 120,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1384,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 120,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1438,
                    .breaks = 7,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 120,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 120,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1481,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 120,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1481,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 144,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1395,
                    .breaks = 116,
                    .shortest_hold = 6,
                    .longest_hold = 7}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 144,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1393,
                    .breaks = 0,
                    .shortest_hold = 6,
                    .longest_hold = 7}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 144,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1438,
                    .breaks = 9,
                    .shortest_hold = 6,
                    .longest_hold = 7}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 144,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1439,
                    .breaks = 0,
                    .shortest_hold = 6,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 144,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1481,
                    .breaks = 458,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k23976,
                .refresh_hz = 144,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1489,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 60,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1454,
                    .breaks = 75,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 60,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1454,
                    .breaks = 75,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 60,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1499,
                    .breaks = 1,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 60,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1499,
                    .breaks = 1,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 60,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1544,
                    .breaks = 15,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 60,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1542,
                    .breaks = 0,
                    .shortest_hold = 2,
                    .longest_hold = 3}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 120,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1454,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 120,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1454,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 120,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1499,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 120,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1499,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 120,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1544,
                    .breaks = 30,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 120,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1542,
                    .breaks = 0,
                    .shortest_hold = 4,
                    .longest_hold = 5}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 144,
                .rate_percent = 97,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1454,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 144,
                .rate_percent = 97,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = false,
                    .shown = 1454,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 144,
                .rate_percent = 100,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1499,
                    .breaks = 60,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 144,
                .rate_percent = 100,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1502,
                    .breaks = 0,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 144,
                .rate_percent = 103,
                .mode = SyncMode::kAudio},
       .expected = {.resampled = false,
                    .shown = 1544,
                    .breaks = 118,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
      {.test = {.frame_rate = k25,
                .refresh_hz = 144,
                .rate_percent = 103,
                .mode = SyncMode::kDisplayResample},
       .expected = {.resampled = true,
                    .shown = 1542,
                    .breaks = 1,
                    .shortest_hold = 5,
                    .longest_hold = 6}},
  };
  return rows;
}

TEST(CatchUpCadenceTest, MatrixMatchesTheRecordedResults) {
  for (const MatrixRow& row : Matrix()) {
    const CadenceResult result = Simulate(row.test);
    EXPECT_EQ(std::abs(result.resample_ratio - 1.0) > 1e-9,
              row.expected.resampled)
        << Name(row.test);
    EXPECT_EQ(result.frames_shown, row.expected.shown) << Name(row.test);
    EXPECT_EQ(result.cadence_breaks, row.expected.breaks) << Name(row.test);
    EXPECT_EQ(result.shortest_hold, row.expected.shortest_hold)
        << Name(row.test);
    EXPECT_EQ(result.longest_hold, row.expected.longest_hold) << Name(row.test);
  }
}

TEST(CatchUpCadenceTest, RunsAreDeterministic) {
  for (const MatrixRow& row : Matrix()) {
    const CadenceResult first = Simulate(row.test);
    const CadenceResult second = Simulate(row.test);
    EXPECT_EQ(first.frames_shown, second.frames_shown) << Name(row.test);
    EXPECT_EQ(first.cadence_breaks, second.cadence_breaks) << Name(row.test);
    EXPECT_EQ(first.cadence, second.cadence) << Name(row.test);
  }
}

TEST(CatchUpCadenceTest, NoFrameIsDroppedAtTheBandExtremes) {
  for (const MatrixRow& row : Matrix()) {
    const CadenceResult result = Simulate(row.test);
    EXPECT_EQ(result.dropped, 0U) << Name(row.test);
    EXPECT_EQ(result.frames_shown + 1, result.frames_due) << Name(row.test);
  }
}

TEST(CatchUpCadenceTest, EveryFrameIsHeldWithinOneRefreshOfTheExactShare) {
  for (const MatrixRow& row : Matrix()) {
    const CadenceResult result = Simulate(row.test);
    const double exact =
        static_cast<double>(row.test.refresh_hz) /
        (Value(row.test.frame_rate) * (row.test.rate_percent / 100.0) *
         result.resample_ratio);
    EXPECT_GE(result.shortest_hold, static_cast<uint32_t>(std::floor(exact)))
        << Name(row.test);
    EXPECT_LE(result.longest_hold, static_cast<uint32_t>(std::ceil(exact)))
        << Name(row.test);
  }
}

TEST(CatchUpCadenceTest, DisplayResampleThatFitsACadenceHoldsIt) {
  for (const MatrixRow& row : Matrix()) {
    if (row.test.mode != SyncMode::kDisplayResample) {
      continue;
    }
    const CadenceResult result = Simulate(row.test);
    if (!result.display_resample || result.cadence.empty()) {
      continue;
    }
    EXPECT_LE(result.cadence_breaks, 1U) << Name(row.test);
    EXPECT_LE(std::abs(result.resample_ratio - 1.0), kResampleMaxChange)
        << Name(row.test);
  }
}

TEST(CatchUpCadenceTest, DisplayResampleFallsBackWhereNoCadenceFits) {
  const CadenceCase fast_film{.frame_rate = k24,
                              .refresh_hz = 60,
                              .rate_percent = 103,
                              .mode = SyncMode::kDisplayResample};
  const CadenceResult fallback = Simulate(fast_film);
  EXPECT_FALSE(fallback.display_resample);
  const CadenceResult audio = Simulate(CadenceCase{.frame_rate = k24,
                                                   .refresh_hz = 60,
                                                   .rate_percent = 103,
                                                   .mode = SyncMode::kAudio});
  EXPECT_EQ(fallback.cadence_breaks, audio.cadence_breaks);
  EXPECT_EQ(fallback.frames_shown, audio.frames_shown);
}
}
}
