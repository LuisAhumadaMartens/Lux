#ifndef UMBRA_DEMUX_PACKED_AUDIO_DEMUXER_H_
#define UMBRA_DEMUX_PACKED_AUDIO_DEMUXER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "umbra/demux/byte_queue.h"
#include "umbra/demux/demuxer.h"

namespace umbra::demux {

enum class PackedAudioKind : uint8_t { kAdts, kMp3, kAc3, kEac3 };

using FrameDecryptor = std::function<absl::StatusOr<std::vector<uint8_t>>(
    std::span<const uint8_t> frame)>;

class PackedAudioDemuxer : public Demuxer {
 public:
  void SetSourceInfo(std::optional<uint64_t> size, bool seekable) override;
  [[nodiscard]] uint64_t NextOffset() const override;
  [[nodiscard]] absl::Status Append(uint64_t offset,
                                    penumbra::SharedBytes bytes) override;
  void EndOfInput() override;
  [[nodiscard]] absl::StatusOr<StepResult> Step() override;
  [[nodiscard]] absl::StatusOr<uint64_t> Seek(const SeekPoint& point) override;
  void Reset(uint64_t offset) override;
  [[nodiscard]] PackedAudioKind kind() const { return kind_; }
  void SetFrameDecryptor(FrameDecryptor decryptor);

 protected:
  PackedAudioDemuxer(DemuxerOutput& output, PackedAudioKind kind);

 private:
  struct FrameHeader {
    size_t size = 0;
    uint32_t sample_rate = 0;
    uint32_t samples = 0;
    uint8_t channels = 0;
    uint8_t object_type = 0;
    uint8_t frequency_index = 0;
    uint8_t channel_configuration = 0;
    bool dependent = false;
  };
  struct AccessUnit {
    size_t size = 0;
    bool complete = false;
  };

  [[nodiscard]] absl::StatusOr<FrameHeader> ParseHeader(
      const std::vector<uint8_t>& bytes) const;
  [[nodiscard]] absl::StatusOr<FrameHeader> ParseDolbyHeader(
      const std::vector<uint8_t>& bytes) const;
  [[nodiscard]] absl::StatusOr<std::optional<StepResult>> GroupEac3AccessUnit(
      FrameHeader& header);
  [[nodiscard]] AccessUnit MeasureEac3AccessUnit(
      const FrameHeader& first) const;
  [[nodiscard]] size_t HeaderBytes() const;
  [[nodiscard]] absl::StatusOr<std::optional<penumbra::StreamInfo>>
  ParseFrameInfo(const penumbra::SharedBytes& frame, FrameHeader& header) const;
  [[nodiscard]] absl::Status ApplyInitialTimestamp(const FrameHeader& header);
  [[nodiscard]] absl::StatusOr<std::optional<StepResult>> StepId3v2(
      const std::vector<uint8_t>& prefix);
  [[nodiscard]] absl::StatusOr<std::optional<StepResult>> StepId3v1(
      const std::vector<uint8_t>& prefix);
  [[nodiscard]] absl::StatusOr<StepResult> StepAudioFrame();
  [[nodiscard]] absl::StatusOr<StepResult> ProcessFrame(
      FrameHeader& header, uint64_t frame_offset,
      const penumbra::SharedBytes& encrypted);
  [[nodiscard]] absl::Status EmitFrame(const FrameHeader& header,
                                       uint64_t frame_offset,
                                       penumbra::SharedBytes frame);
  [[nodiscard]] absl::Status ProcessId3(size_t tag_size);
  [[nodiscard]] absl::Status Announce(const FrameHeader& header,
                                      const penumbra::StreamInfo* parsed_info);
  [[nodiscard]] std::optional<uint64_t> DurationSamples() const;
  void UpdateSeekMap();
  [[nodiscard]] bool ParseXing(const std::vector<uint8_t>& frame,
                               const FrameHeader& header);

  DemuxerOutput& output_;
  PackedAudioKind kind_ = PackedAudioKind::kAdts;
  ByteQueue queue_;
  std::optional<uint64_t> source_size_;
  bool seekable_ = true;
  bool ended_ = false;
  bool initialized_ = false;
  bool discontinuity_pending_ = false;
  bool metadata_announced_ = false;
  bool xing_seen_ = false;
  uint64_t metadata_stream_id_ = 1;
  uint64_t frames_ = 0;
  uint64_t total_samples_ = 0;
  uint64_t duration_samples_ = 0;
  uint32_t sample_rate_ = 0;
  uint32_t channels_ = 0;
  uint32_t samples_per_frame_ = 0;
  uint32_t encoder_delay_ = 0;
  uint32_t encoder_padding_ = 0;
  std::optional<int64_t> timestamp_90khz_;
  std::optional<int64_t> timestamp_reference_90khz_;
  std::shared_ptr<std::vector<SeekPoint>> points_ =
      std::make_shared<std::vector<SeekPoint>>();
  uint64_t indexed_end_offset_ = 0;
  bool seek_map_published_ = false;
  std::optional<uint64_t> published_samples_;
  std::optional<uint64_t> end_samples_;
  absl::Status failure_;
  FrameDecryptor frame_decryptor_;
};

class AdtsDemuxer final : public PackedAudioDemuxer {
 public:
  explicit AdtsDemuxer(DemuxerOutput& output)
      : PackedAudioDemuxer(output, PackedAudioKind::kAdts) {}
  [[nodiscard]] source::SourceType Type() const override {
    return source::SourceType::kAdts;
  }
};

class Mp3Demuxer final : public PackedAudioDemuxer {
 public:
  explicit Mp3Demuxer(DemuxerOutput& output)
      : PackedAudioDemuxer(output, PackedAudioKind::kMp3) {}
  [[nodiscard]] source::SourceType Type() const override {
    return source::SourceType::kMp3;
  }
};

class Ac3Demuxer final : public PackedAudioDemuxer {
 public:
  explicit Ac3Demuxer(DemuxerOutput& output)
      : PackedAudioDemuxer(output, PackedAudioKind::kAc3) {}
  [[nodiscard]] source::SourceType Type() const override {
    return source::SourceType::kAc3;
  }
};

class Eac3Demuxer final : public PackedAudioDemuxer {
 public:
  explicit Eac3Demuxer(DemuxerOutput& output)
      : PackedAudioDemuxer(output, PackedAudioKind::kEac3) {}
  [[nodiscard]] source::SourceType Type() const override {
    return source::SourceType::kEac3;
  }
};

}

#endif
