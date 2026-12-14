#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "demux_fuzz_support.h"
#include "fuzz_target.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/flv_demuxer.h"
#include "umbra/demux/flv_script.h"
#include "umbra/demux/flv_streams.h"

namespace {

constexpr std::size_t kMaxSteps = 200000;
constexpr std::size_t kMaxFetchedBytes = std::size_t{1} << 26;

void Check(bool condition) {
  if (!condition) {
    std::abort();
  }
}

class CountingOutput final : public umbra::demux::DemuxerOutput {
 public:
  void OnStreams(std::vector<penumbra::StreamInfo> streams) override {
    Check(!streams.empty());
    for (const penumbra::StreamInfo& stream : streams) {
      Check(stream.time_base.is_positive());
    }
  }
  void OnMetadataStream(
      const umbra::demux::MetadataStreamInfo& stream) override {
    Check(stream.stream_id != 0);
  }
  void OnSeekMap(std::shared_ptr<const umbra::demux::SeekMap> map) override {
    seek_map = std::move(map);
  }
  void OnSample(penumbra::EncodedSample sample) override {
    Check(sample.pts.is_known());
    Check(sample.dts.is_known());
    Check(sample.duration.is_known());
    ++samples;
  }
  void OnTimedMetadata(umbra::demux::TimedMetadataItem item) override {
    Check(item.stream_id != 0);
  }
  void OnProducerReferenceTime(
      const umbra::demux::ProducerReferenceTime& reference) override {
    Check(reference.media_time.is_known());
  }

  std::shared_ptr<const umbra::demux::SeekMap> seek_map;
  std::size_t samples = 0;
};

void CheckError(const absl::Status& status) {
  Check(status.code() == absl::StatusCode::kDataLoss ||
        status.code() == absl::StatusCode::kUnimplemented);
}

bool Drive(umbra::demux::Demuxer& demuxer, std::span<const std::uint8_t> input,
           std::size_t chunk) {
  std::size_t fetched = 0;
  for (std::size_t step_count = 0; step_count < kMaxSteps; ++step_count) {
    const absl::StatusOr<umbra::demux::StepResult> step = demuxer.Step();
    if (!step.ok()) {
      CheckError(step.status());
      return false;
    }
    if (step->kind == umbra::demux::StepKind::kEndOfStream) {
      return true;
    }
    if (step->kind != umbra::demux::StepKind::kNeedMoreData) {
      continue;
    }
    const std::uint64_t offset = demuxer.NextOffset();
    if (offset >= input.size() || fetched > kMaxFetchedBytes) {
      demuxer.EndOfInput();
      continue;
    }
    const std::size_t count = std::min<std::size_t>(
        chunk, input.size() - static_cast<std::size_t>(offset));
    fetched += count;
    Check(demuxer
              .Append(offset, penumbra::SharedBytes::Copy(input.subspan(
                                  static_cast<std::size_t>(offset), count)))
              .ok());
  }
  return false;
}

void SeekAndDrive(umbra::demux::FlvDemuxer& demuxer,
                  const umbra::demux::SeekMap& map,
                  std::span<const std::uint8_t> body, std::size_t chunk,
                  std::int64_t milliseconds) {
  const auto point =
      map.SeekPointFor(penumbra::MediaTime::FromMilliseconds(milliseconds));
  if (!point.has_value()) {
    return;
  }
  const absl::StatusOr<std::uint64_t> offset = demuxer.Seek(*point);
  if (!offset.ok()) {
    CheckError(offset.status());
    return;
  }
  Check(demuxer.NextOffset() == *offset);
  Drive(demuxer, body, chunk);
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size == 0) {
    return 0;
  }
  const lux::fuzz::DemuxInput fuzz_input =
      lux::fuzz::ConsumeDemuxInput(data, size);
  const std::uint8_t selector = fuzz_input.selector;
  const std::span<const std::uint8_t> body(fuzz_input.file_bytes);
  static_cast<void>(umbra::demux::ParseFlvMetadata(body));
  static_cast<void>(umbra::demux::ParseFlvMp3Header(body));
  static_cast<void>(umbra::demux::ReadVp9KeyframeSize(body));
  static constexpr std::array<std::size_t, 5> kChunks = {1, 7, 64, 1500, 65536};
  const std::size_t chunk = kChunks.at(selector % kChunks.size());
  const bool seekable = (selector & 0x08) == 0;
  CountingOutput output;
  umbra::demux::FlvDemuxer demuxer(output);
  demuxer.SetSourceInfo((selector & 0x10) == 0
                            ? std::optional<std::uint64_t>(body.size())
                            : std::nullopt,
                        seekable);
  const bool finished = Drive(demuxer, body, chunk);
  if (finished && output.seek_map != nullptr && output.seek_map->IsSeekable()) {
    SeekAndDrive(demuxer, *output.seek_map, body, chunk,
                 static_cast<std::int64_t>(selector >> 5) * 700);
    for (const std::uint8_t operation : fuzz_input.seek_operations) {
      SeekAndDrive(demuxer, *output.seek_map, body, chunk,
                   static_cast<std::int64_t>(operation) * 1000);
    }
  }
  return 0;
}
