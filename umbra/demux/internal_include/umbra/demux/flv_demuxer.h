#ifndef UMBRA_DEMUX_FLV_DEMUXER_H_
#define UMBRA_DEMUX_FLV_DEMUXER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/demux/byte_queue.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/flv_script.h"
#include "umbra/demux/flv_streams.h"

namespace umbra::demux {

class FlvDemuxer final : public Demuxer {
 public:
  [[nodiscard]] source::SourceType Type() const override {
    return source::SourceType::kFlv;
  }
  explicit FlvDemuxer(DemuxerOutput& output);

  void SetSourceInfo(std::optional<uint64_t> size, bool seekable) override;
  [[nodiscard]] uint64_t NextOffset() const override;
  [[nodiscard]] bool LeftOutVideo() const override;
  [[nodiscard]] absl::Status Append(uint64_t offset,
                                    penumbra::SharedBytes bytes) override;
  void EndOfInput() override;
  [[nodiscard]] absl::StatusOr<StepResult> Step() override;
  [[nodiscard]] absl::StatusOr<uint64_t> Seek(const SeekPoint& point) override;
  void Reset(uint64_t offset) override;

 private:
  enum class State : uint8_t {
    kHeader,
    kTags,
    kTailSize,
    kTailTag,
    kFinished,
  };

  enum class VideoPacket : uint8_t {
    kIgnore,
    kSequenceStart,
    kFrame,
    kSequenceEnd,
  };

  struct VideoHeader {
    VideoPacket packet = VideoPacket::kIgnore;
    FlvVideoCodec codec = FlvVideoCodec::kUnsupported;
    bool known_codec = false;
    bool key_frame = false;
    int32_t composition_ms = 0;
    size_t payload_offset = 0;
  };

  struct Track {
    uint32_t track_id = 0;
    bool declared = false;
    bool unsupported = false;
    bool configured = false;
    bool announced = false;
    bool wait_for_key = false;
    bool discontinuity = false;
    FlvVideoCodec video_codec = FlvVideoCodec::kUnsupported;
    penumbra::StreamInfo info;
    std::shared_ptr<const penumbra::StreamInfo> config_change;
    penumbra::Rational audio_tick;
    int32_t frame_samples = 0;
    penumbra::EncodedSample held;
    bool holding = false;
    int64_t last_duration_ms = 0;
  };

  struct TagHeader {
    uint8_t type = 0;
    uint32_t size = 0;
    uint32_t timestamp = 0;
  };

  using StepOutcome = absl::StatusOr<std::optional<StepResult>>;

  [[nodiscard]] absl::StatusOr<StepResult> StepInner();
  [[nodiscard]] StepOutcome StepHeader();
  [[nodiscard]] StepOutcome StepTag();
  [[nodiscard]] StepOutcome StepTailSize();
  [[nodiscard]] StepOutcome StepTailTag();
  [[nodiscard]] StepOutcome FinishInput();
  [[nodiscard]] StepResult NeedMore(size_t wanted) const;

  [[nodiscard]] absl::Status ProcessTag(const TagHeader& header,
                                        const penumbra::SharedBytes& payload,
                                        uint64_t tag_offset);
  [[nodiscard]] absl::Status HandleAudio(uint32_t raw_timestamp,
                                         const penumbra::SharedBytes& payload,
                                         uint64_t tag_offset);
  [[nodiscard]] absl::Status HandleAudioFrame(
      uint32_t raw_timestamp, const penumbra::SharedBytes& payload,
      size_t offset, bool aac, uint64_t tag_offset);
  [[nodiscard]] absl::Status HandleVideo(uint32_t raw_timestamp,
                                         const penumbra::SharedBytes& payload,
                                         uint64_t tag_offset);
  void HandleScript(const penumbra::SharedBytes& payload);

  [[nodiscard]] static std::optional<VideoHeader> ParseVideoHeader(
      std::span<const uint8_t> payload);
  [[nodiscard]] absl::Status SetVideoConfig(FlvVideoCodec codec,
                                            std::span<const uint8_t> record);
  void SetAudioConfig(FlvAudioStream stream);
  [[nodiscard]] absl::Status OnAacConfig(std::span<const uint8_t> record);
  void ApplyConfig(Track& track, penumbra::StreamInfo info) const;
  void EmitAudio(uint32_t raw_timestamp, const penumbra::SharedBytes& payload,
                 size_t offset, uint64_t tag_offset);
  static void FillVp9Size(Track& track, std::span<const uint8_t> frame);
  void PushVideo(Track& track, penumbra::EncodedSample sample);
  void FlushHeld(Track& track);
  void Emit(penumbra::EncodedSample sample);
  void RecordPoint(int64_t time_ms, uint64_t tag_offset, bool key_frame);

  [[nodiscard]] int64_t Unwrap(uint32_t raw_timestamp);
  [[nodiscard]] int64_t IndexShiftMs() const;
  [[nodiscard]] absl::Status TryAnnounce(bool force);
  void Announce();
  void BuildSeekPoints();
  void EmitSeekMap();
  void BeginTail();
  void FinishTail(std::optional<int64_t> duration_ms);
  void ResetTracks();
  [[nodiscard]] bool TailApplicable() const;

  DemuxerOutput& output_;
  ByteQueue queue_;
  State state_ = State::kHeader;
  std::optional<uint64_t> source_size_;
  bool seekable_ = true;
  bool ended_ = false;
  absl::Status failure_;

  uint64_t first_tag_offset_ = 0;
  std::array<Track, 2> tracks_;
  std::optional<FlvMetadata> metadata_;
  bool announced_ = false;
  size_t tags_since_config_ = 0;
  size_t emitted_ = 0;
  std::vector<penumbra::EncodedSample> pending_;

  std::optional<int64_t> origin_ms_;
  std::optional<int64_t> cursor_ms_;
  uint32_t last_raw_ = 0;

  std::vector<SeekPoint> points_;
  bool indexed_ = false;
  size_t published_points_ = 0;

  std::optional<uint64_t> seek_request_;
  uint64_t resume_offset_ = 0;
  uint32_t tail_tag_size_ = 0;
  bool tail_done_ = false;
  std::optional<int64_t> tail_duration_ms_;
};

}

#endif
