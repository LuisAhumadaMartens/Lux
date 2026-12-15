#include <cstddef>
#include <cstdint>

#include "benchmark/benchmark.h"
#include "mp4_builder.h"
#include "test_support.h"
#include "ts_builder.h"
#include "umbra/demux/mp4_demuxer.h"
#include "umbra/demux/ts_demuxer.h"

namespace umbra::demux::test {
namespace {

constexpr size_t kChunkBytes = 65536;

TrackSpec VideoTrack(uint32_t id, size_t count) {
  TrackSpec track;
  track.id = id;
  track.timescale = 30000;
  track.codec = TestCodec::kAvc;
  for (size_t index = 0; index < count; ++index) {
    track.samples.push_back(
        MakeSample(1200 + (static_cast<uint32_t>(index % 7) * 40), 1001, 0,
                   index % 30 == 0));
  }
  return track;
}

TrackSpec AudioTrack(uint32_t id, size_t count) {
  TrackSpec track;
  track.id = id;
  track.timescale = 44100;
  track.codec = TestCodec::kAac;
  for (size_t index = 0; index < count; ++index) {
    track.samples.push_back(MakeSample(180, 1024, 0, true));
  }
  return track;
}

void DemuxProgressiveMp4(benchmark::State& state) {
  const auto frames = static_cast<size_t>(state.range(0));
  ProgressiveSpec spec;
  spec.tracks = {VideoTrack(1, frames), AudioTrack(2, frames * 2)};
  const BuiltFile file = BuildProgressive(spec);
  for (auto _ : state) {
    static_cast<void>(_);
    RecordingOutput output;
    Mp4Demuxer demuxer(output);
    const DriveResult result = Drive(demuxer, file, kChunkBytes);
    if (!result.status.ok()) {
      state.SkipWithError("demuxing failed");
      return;
    }
    benchmark::DoNotOptimize(output.samples.size());
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(file.size));
  state.SetItemsProcessed(state.iterations() *
                          static_cast<std::int64_t>(frames * 3));
}

BENCHMARK(DemuxProgressiveMp4)->Arg(300)->Arg(3000);

void DemuxFragmentedMp4(benchmark::State& state) {
  const auto fragments = static_cast<size_t>(state.range(0));
  FragmentedSpec spec;
  spec.tracks = {VideoTrack(1, 0), AudioTrack(2, 0)};
  spec.fragments = fragments;
  spec.samples_per_fragment = 60;
  const FragmentedFile file = BuildFragmented(spec);
  for (auto _ : state) {
    static_cast<void>(_);
    RecordingOutput output;
    Mp4Demuxer demuxer(output);
    const DriveResult result = DriveBytes(demuxer, file.bytes, kChunkBytes);
    if (!result.status.ok()) {
      state.SkipWithError("demuxing failed");
      return;
    }
    benchmark::DoNotOptimize(output.samples.size());
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(file.bytes.size()));
}

BENCHMARK(DemuxFragmentedMp4)->Arg(10)->Arg(100);

void DemuxTransportStream(benchmark::State& state) {
  SyntheticSpec spec;
  spec.frames = static_cast<size_t>(state.range(0));
  const Bytes data = Flatten(BuildSynthetic(spec).packets);
  for (auto _ : state) {
    static_cast<void>(_);
    RecordingOutput output;
    TsDemuxer demuxer(output, {});
    const DriveResult result = DriveBytes(demuxer, data, kChunkBytes);
    if (!result.status.ok()) {
      state.SkipWithError("demuxing failed");
      return;
    }
    benchmark::DoNotOptimize(output.samples.size());
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(data.size()));
}

BENCHMARK(DemuxTransportStream)->Arg(250)->Arg(2500);

}
}
