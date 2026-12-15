#include <cstddef>
#include <cstdint>

#include "benchmark/benchmark.h"
#include "umbra/abr/policy.h"

namespace umbra::abr {
namespace {

AbrSnapshot Snapshot(std::size_t renditions) {
  AbrSnapshot snapshot;
  snapshot.bandwidth_estimate_bps = 6000000;
  snapshot.buffer_ms = 20000;
  snapshot.now_ms = 120000;
  snapshot.last_switch_ms = 60000;
  snapshot.segment_duration_ms = 4000;
  snapshot.current_rendition_id = 1;
  for (std::size_t i = 0; i < renditions; ++i) {
    const auto step = static_cast<std::int64_t>(i);
    snapshot.candidates.push_back(
        {.id = i + 1,
         .bitrate_bps = 300000 + (step * 400000),
         .height = static_cast<std::int32_t>(240 + (step * 60)),
         .frame_rate_numerator = 30,
         .frame_rate_denominator = 1,
         .score = 0.1 + (static_cast<double>(i) * 0.05),
         .filter_id = ""});
  }
  return snapshot;
}

void DecideRendition(benchmark::State& state) {
  const AbrSnapshot snapshot =
      Snapshot(static_cast<std::size_t>(state.range(0)));
  const auto policy = CreateAbrPolicy();
  for (auto _ : state) {
    static_cast<void>(_);
    AbrDecision decision = policy->Decide(snapshot);
    benchmark::DoNotOptimize(decision.rendition_id);
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(DecideRendition)->Arg(4)->Arg(12)->Arg(48);

}
}
