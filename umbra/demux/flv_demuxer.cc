#include "umbra/demux/flv_demuxer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/base/status.h"
#include "umbra/codec/reader_util.h"
#include "umbra/codec/video_geometry.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/flv_script.h"
#include "umbra/demux/flv_streams.h"

namespace umbra::demux {
namespace {

constexpr penumbra::Rational kMillisecondBase = penumbra::Rational::Of(1, 1000);
constexpr size_t kFileHeaderBytes = 9;
constexpr size_t kTagHeaderBytes = 11;
constexpr size_t kPreviousTagSizeBytes = 4;
constexpr uint32_t kMaxDataOffset = uint32_t{1} << 20;
constexpr size_t kStepBudgetTags = 64;
constexpr size_t kForcedAnnounceTags = 64;
constexpr size_t kSeekMapRefreshPoints = 8;
constexpr int64_t kTimelineResetMs = 10000;
constexpr int64_t kAudioPointSpacingMs = 1000;

constexpr uint8_t kTagAudio = 8;
constexpr uint8_t kTagVideo = 9;
constexpr uint8_t kTagScript = 18;
constexpr uint8_t kTagFilterFlag = 0x20;
constexpr uint8_t kTagTypeMask = 0x1f;

constexpr uint8_t kSoundFormatMp3 = 2;
constexpr uint8_t kSoundFormatAac = 10;
constexpr uint8_t kSoundFormatMp3Narrow = 14;
constexpr uint8_t kSoundFormatExHeader = 9;
constexpr uint8_t kAacSequenceHeader = 0;
constexpr uint8_t kAacRawFrame = 1;
constexpr uint8_t kExAudioSequenceStart = 0;
constexpr uint8_t kExAudioCodedFrames = 1;

constexpr uint8_t kFrameTypeKey = 1;
constexpr uint8_t kFrameTypeCommand = 5;
constexpr uint8_t kVideoCodecAvc = 7;
constexpr uint8_t kVideoCodecHevc = 12;
constexpr uint8_t kExVideoSequenceStart = 0;
constexpr uint8_t kExVideoCodedFrames = 1;
constexpr uint8_t kExVideoSequenceEnd = 2;
constexpr uint8_t kExVideoCodedFramesX = 3;
constexpr uint8_t kAvcSequenceHeader = 0;
constexpr uint8_t kAvcNalUnits = 1;
constexpr uint8_t kAvcEndOfSequence = 2;

constexpr uint32_t kFourccAvc = 0x61766331U;
constexpr uint32_t kFourccHevc = 0x68766331U;
constexpr uint32_t kFourccAv1 = 0x61763031U;
constexpr uint32_t kFourccVp9 = 0x76703039U;
constexpr uint32_t kFourccAac = 0x6d703461U;
constexpr uint32_t kFourccMp3 = 0x2e6d7033U;

constexpr size_t kVideoIndex = 0;
constexpr size_t kAudioIndex = 1;

penumbra::Timestamp Milliseconds(int64_t value) {
  return penumbra::Timestamp{.value = value, .time_base = kMillisecondBase};
}

uint32_t ReadU24(std::span<const uint8_t> bytes) {
  return (static_cast<uint32_t>(bytes[0]) << 16U) |
         (static_cast<uint32_t>(bytes[1]) << 8U) | bytes[2];
}

uint32_t ReadU32(std::span<const uint8_t> bytes) {
  return (static_cast<uint32_t>(bytes[0]) << 24U) |
         (static_cast<uint32_t>(bytes[1]) << 16U) |
         (static_cast<uint32_t>(bytes[2]) << 8U) | bytes[3];
}

int32_t ReadS24(std::span<const uint8_t> bytes) {
  auto value = static_cast<int32_t>(ReadU24(bytes));
  if ((value & 0x800000) != 0) {
    value -= 0x1000000;
  }
  return value;
}

bool SameConfig(const penumbra::StreamInfo& a, const penumbra::StreamInfo& b) {
  return a.codec == b.codec &&
         std::ranges::equal(a.codec_config.span(), b.codec_config.span());
}

class FlvSeekMap final : public SeekMap {
 public:
  FlvSeekMap(std::vector<SeekPoint> points, penumbra::TimeDelta duration,
             bool seekable)
      : points_(std::move(points)), duration_(duration), seekable_(seekable) {}

  [[nodiscard]] bool IsSeekable() const override { return seekable_; }
  [[nodiscard]] penumbra::TimeDelta Duration() const override {
    return duration_;
  }
  [[nodiscard]] std::optional<SeekPoint> SeekPointFor(
      penumbra::MediaTime target) const override {
    if (!seekable_ || points_.empty() || !target.is_finite()) {
      return std::nullopt;
    }
    std::optional<SeekPoint> result;
    for (const SeekPoint& point : points_) {
      if (point.time > target) {
        break;
      }
      result = point;
    }
    return result.has_value() ? result
                              : std::optional<SeekPoint>(points_.front());
  }

 private:
  std::vector<SeekPoint> points_;
  penumbra::TimeDelta duration_;
  bool seekable_ = false;
};

}

FlvDemuxer::FlvDemuxer(DemuxerOutput& output) : output_(output) {
  ResetTracks();
}

void FlvDemuxer::SetSourceInfo(std::optional<uint64_t> size, bool seekable) {
  source_size_ = size;
  seekable_ = seekable;
}

uint64_t FlvDemuxer::NextOffset() const { return queue_.EndOffset(); }

absl::Status FlvDemuxer::Append(uint64_t offset, penumbra::SharedBytes bytes) {
  if (!failure_.ok()) {
    return failure_;
  }
  if (offset != queue_.EndOffset()) {
    return absl::FailedPreconditionError("FLV append offset mismatch");
  }
  queue_.Append(std::move(bytes));
  return absl::OkStatus();
}

void FlvDemuxer::EndOfInput() { ended_ = true; }

StepResult FlvDemuxer::NeedMore(size_t wanted) const {
  return StepResult::NeedMoreData(queue_.EndOffset(),
                                  std::max<size_t>(wanted, 1));
}

absl::StatusOr<StepResult> FlvDemuxer::Step() {
  if (!failure_.ok()) {
    return failure_;
  }
  absl::StatusOr<StepResult> result = StepInner();
  if (!result.ok()) {
    failure_ = result.status();
  }
  return result;
}

absl::StatusOr<StepResult> FlvDemuxer::StepInner() {
  for (size_t budget = 0; budget < kStepBudgetTags; ++budget) {
    if (seek_request_.has_value()) {
      const uint64_t offset = *seek_request_;
      seek_request_.reset();
      queue_.Reset(offset);
      ended_ = false;
      return StepResult::Seek(offset);
    }
    StepOutcome outcome{std::optional<StepResult>()};
    switch (state_) {
      case State::kHeader:
        outcome = StepHeader();
        break;
      case State::kTags:
        outcome = StepTag();
        break;
      case State::kTailSize:
        outcome = StepTailSize();
        break;
      case State::kTailTag:
        outcome = StepTailTag();
        break;
      case State::kFinished:
        return StepResult::EndOfStream();
    }
    if (!outcome.ok()) {
      return outcome.status();
    }
    if (outcome->has_value()) {
      return **outcome;
    }
    if (emitted_ > 0) {
      emitted_ = 0;
      return StepResult::Yield();
    }
  }
  return StepResult::Yield();
}

FlvDemuxer::StepOutcome FlvDemuxer::StepHeader() {
  constexpr size_t kNeeded = kFileHeaderBytes + kPreviousTagSizeBytes;
  if (queue_.size() < kNeeded) {
    if (ended_) {
      return codec::Corrupt("truncated FLV header");
    }
    return std::optional<StepResult>(NeedMore(kNeeded - queue_.size()));
  }
  const std::vector<uint8_t> head = queue_.Peek(kNeeded);
  if (head[0] != 'F' || head[1] != 'L' || head[2] != 'V' || head[3] != 1) {
    return codec::Corrupt("not an FLV file");
  }
  const uint32_t data_offset = ReadU32(std::span(head).subspan(5, 4));
  if (data_offset < kFileHeaderBytes || data_offset > kMaxDataOffset) {
    return codec::Corrupt("FLV header has an invalid data offset");
  }
  const uint64_t consumed = uint64_t{data_offset} + kPreviousTagSizeBytes;
  if (queue_.size() < consumed) {
    if (ended_) {
      return codec::Corrupt("truncated FLV header");
    }
    return std::optional<StepResult>(
        NeedMore(static_cast<size_t>(consumed - queue_.size())));
  }
  const uint8_t flags = head[4];
  const bool has_video = (flags & 0x01U) != 0;
  const bool has_audio = (flags & 0x04U) != 0;
  if (has_video || has_audio) {
    tracks_.at(kVideoIndex).declared = has_video;
    tracks_.at(kAudioIndex).declared = has_audio;
  }
  queue_.Discard(consumed);
  first_tag_offset_ = queue_.StartOffset();
  state_ = State::kTags;
  return std::optional<StepResult>();
}

FlvDemuxer::StepOutcome FlvDemuxer::StepTag() {
  if (queue_.size() < kTagHeaderBytes) {
    if (!ended_) {
      return std::optional<StepResult>(
          NeedMore(kTagHeaderBytes - queue_.size()));
    }
    return FinishInput();
  }
  const std::vector<uint8_t> head = queue_.Peek(kTagHeaderBytes);
  const std::span<const uint8_t> head_bytes(head);
  const TagHeader header = {
      .type = head[0],
      .size = ReadU24(head_bytes.subspan(1, 3)),
      .timestamp = (static_cast<uint32_t>(head[7]) << 24U) |
                   ReadU24(head_bytes.subspan(4, 3))};
  const size_t body_end = kTagHeaderBytes + header.size;
  const size_t full = body_end + kPreviousTagSizeBytes;
  if (queue_.size() < full) {
    if (!ended_) {
      return std::optional<StepResult>(NeedMore(full - queue_.size()));
    }
    if (queue_.size() < body_end) {
      return FinishInput();
    }
  }
  const uint64_t tag_offset = queue_.StartOffset();
  const std::optional<penumbra::SharedBytes> bytes =
      queue_.Read(std::min(queue_.size(), full));
  if (!bytes.has_value()) {
    return codec::Corrupt("FLV tag is unavailable");
  }
  const std::optional<penumbra::SharedBytes> payload =
      bytes->Slice(kTagHeaderBytes, header.size);
  if (!payload.has_value()) {
    return codec::Corrupt("FLV tag is truncated");
  }
  LUX_RETURN_IF_ERROR(ProcessTag(header, *payload, tag_offset));
  LUX_RETURN_IF_ERROR(TryAnnounce(false));
  if (announced_ && !indexed_ && seekable_ &&
      points_.size() >= published_points_ + kSeekMapRefreshPoints) {
    EmitSeekMap();
  }
  return std::optional<StepResult>();
}

FlvDemuxer::StepOutcome FlvDemuxer::FinishInput() {
  for (Track& track : tracks_) {
    FlushHeld(track);
  }
  LUX_RETURN_IF_ERROR(TryAnnounce(true));
  if (announced_ && !indexed_ && seekable_) {
    EmitSeekMap();
  }
  state_ = State::kFinished;
  return std::optional<StepResult>(StepResult::EndOfStream());
}

absl::Status FlvDemuxer::ProcessTag(const TagHeader& header,
                                    const penumbra::SharedBytes& payload,
                                    uint64_t tag_offset) {
  if ((header.type & kTagFilterFlag) != 0) {
    return codec::Unsupported("encrypted FLV tags");
  }
  switch (header.type & kTagTypeMask) {
    case kTagAudio:
      return HandleAudio(header.timestamp, payload, tag_offset);
    case kTagVideo:
      return HandleVideo(header.timestamp, payload, tag_offset);
    case kTagScript:
      HandleScript(payload);
      return absl::OkStatus();
    default:
      return absl::OkStatus();
  }
}

void FlvDemuxer::HandleScript(const penumbra::SharedBytes& payload) {
  if (announced_ || metadata_.has_value()) {
    return;
  }
  metadata_ = ParseFlvMetadata(payload.span());
}

int64_t FlvDemuxer::Unwrap(uint32_t raw_timestamp) {
  if (!cursor_ms_.has_value()) {
    origin_ms_ = raw_timestamp;
    cursor_ms_ = raw_timestamp;
    last_raw_ = raw_timestamp;
    return 0;
  }
  const int64_t origin = origin_ms_.value_or(0);
  const auto delta = static_cast<int32_t>(raw_timestamp - last_raw_);
  last_raw_ = raw_timestamp;
  if (delta < -kTimelineResetMs) {
    for (Track& track : tracks_) {
      track.discontinuity = true;
    }
    return *cursor_ms_ - origin;
  }
  *cursor_ms_ += delta;
  return *cursor_ms_ - origin;
}

absl::Status FlvDemuxer::HandleAudio(uint32_t raw_timestamp,
                                     const penumbra::SharedBytes& payload,
                                     uint64_t tag_offset) {
  Track& track = tracks_.at(kAudioIndex);
  const std::span<const uint8_t> data = payload.span();
  if (track.unsupported || data.empty()) {
    return absl::OkStatus();
  }
  const uint8_t format = data[0] >> 4U;
  if (format == kSoundFormatExHeader) {
    if (data.size() < 5) {
      return absl::OkStatus();
    }
    const uint8_t packet_type = data[0] & 0x0fU;
    const uint32_t fourcc = ReadU32(data.subspan(1, 4));
    if (fourcc != kFourccAac && fourcc != kFourccMp3) {
      track.unsupported = !track.configured;
      return absl::OkStatus();
    }
    const bool aac = fourcc == kFourccAac;
    if (packet_type == kExAudioSequenceStart) {
      return aac ? OnAacConfig(data.subspan(5)) : absl::OkStatus();
    }
    if (packet_type == kExAudioCodedFrames) {
      return HandleAudioFrame(raw_timestamp, payload, 5, aac, tag_offset);
    }
    return absl::OkStatus();
  }
  if (format == kSoundFormatAac) {
    if (data.size() < 2) {
      return absl::OkStatus();
    }
    if (data[1] == kAacSequenceHeader) {
      return OnAacConfig(data.subspan(2));
    }
    if (data[1] == kAacRawFrame) {
      return HandleAudioFrame(raw_timestamp, payload, 2, true, tag_offset);
    }
    return absl::OkStatus();
  }
  if (format == kSoundFormatMp3 || format == kSoundFormatMp3Narrow) {
    return HandleAudioFrame(raw_timestamp, payload, 1, false, tag_offset);
  }
  track.unsupported = !track.configured;
  return absl::OkStatus();
}

absl::Status FlvDemuxer::OnAacConfig(std::span<const uint8_t> record) {
  const Track& track = tracks_.at(kAudioIndex);
  LUX_ASSIGN_OR_RETURN(FlvAudioStream stream,
                       BuildFlvAacStream(track.track_id, record));
  SetAudioConfig(std::move(stream));
  return absl::OkStatus();
}

void FlvDemuxer::SetAudioConfig(FlvAudioStream stream) {
  Track& track = tracks_.at(kAudioIndex);
  const std::optional<penumbra::Rational> tick =
      penumbra::Rational::Create(1, stream.timing_rate);
  if (!tick.has_value()) {
    return;
  }
  track.audio_tick = *tick;
  track.frame_samples = stream.frame_samples;
  ApplyConfig(track, std::move(stream.info));
}

void FlvDemuxer::ApplyConfig(Track& track, penumbra::StreamInfo info) const {
  if (announced_ && !track.announced) {
    track.unsupported = true;
    return;
  }
  if (track.configured && SameConfig(track.info, info)) {
    return;
  }
  track.info = std::move(info);
  track.configured = true;
  if (track.announced) {
    track.config_change =
        std::make_shared<const penumbra::StreamInfo>(track.info);
  }
}

absl::Status FlvDemuxer::HandleAudioFrame(uint32_t raw_timestamp,
                                          const penumbra::SharedBytes& payload,
                                          size_t offset, bool aac,
                                          uint64_t tag_offset) {
  const Track& track = tracks_.at(kAudioIndex);
  const std::span<const uint8_t> body = payload.span().subspan(offset);
  if (body.empty()) {
    return absl::OkStatus();
  }
  if (aac) {
    if (!track.configured || track.info.codec != penumbra::CodecId::kAac) {
      return absl::OkStatus();
    }
  } else if (!track.configured) {
    const std::optional<FlvMp3Frame> frame = ParseFlvMp3Header(body);
    if (!frame.has_value()) {
      return absl::OkStatus();
    }
    SetAudioConfig(BuildFlvMp3Stream(track.track_id, *frame));
  } else if (track.info.codec != penumbra::CodecId::kMp3) {
    return absl::OkStatus();
  }
  EmitAudio(raw_timestamp, payload, offset, tag_offset);
  return absl::OkStatus();
}

void FlvDemuxer::EmitAudio(uint32_t raw_timestamp,
                           const penumbra::SharedBytes& payload, size_t offset,
                           uint64_t tag_offset) {
  Track& track = tracks_.at(kAudioIndex);
  const int64_t dts = Unwrap(raw_timestamp);
  const std::optional<penumbra::SharedBytes> body =
      payload.Slice(offset, payload.size() - offset);
  if (!body.has_value()) {
    return;
  }
  penumbra::EncodedSample sample;
  sample.track_id = track.track_id;
  sample.data = *body;
  sample.dts = Milliseconds(dts);
  sample.pts = sample.dts;
  sample.duration = penumbra::Timestamp{.value = track.frame_samples,
                                        .time_base = track.audio_tick};
  sample.key_frame = true;
  sample.discontinuity = std::exchange(track.discontinuity, false);
  sample.config_change = std::move(track.config_change);
  track.config_change = nullptr;
  if (!tracks_.at(kVideoIndex).configured) {
    RecordPoint(dts, tag_offset, false);
  }
  Emit(std::move(sample));
}

std::optional<FlvDemuxer::VideoHeader> FlvDemuxer::ParseVideoHeader(
    std::span<const uint8_t> payload) {
  if (payload.empty()) {
    return std::nullopt;
  }
  VideoHeader header;
  const uint8_t first = payload[0];
  if ((first & 0x80U) != 0) {
    const uint8_t frame_type = (first >> 4U) & 7U;
    const uint8_t packet_type = first & 0x0fU;
    if (frame_type == kFrameTypeCommand || payload.size() < 5) {
      return std::nullopt;
    }
    switch (ReadU32(payload.subspan(1, 4))) {
      case kFourccAvc:
        header.codec = FlvVideoCodec::kAvc;
        break;
      case kFourccHevc:
        header.codec = FlvVideoCodec::kHevc;
        break;
      case kFourccAv1:
        header.codec = FlvVideoCodec::kAv1;
        break;
      case kFourccVp9:
        header.codec = FlvVideoCodec::kVp9;
        break;
      default:
        return header;
    }
    header.known_codec = true;
    header.key_frame = frame_type == kFrameTypeKey;
    header.payload_offset = 5;
    switch (packet_type) {
      case kExVideoSequenceStart:
        header.packet = VideoPacket::kSequenceStart;
        break;
      case kExVideoCodedFrames:
        header.packet = VideoPacket::kFrame;
        if (header.codec == FlvVideoCodec::kAvc ||
            header.codec == FlvVideoCodec::kHevc) {
          if (payload.size() < 8) {
            return std::nullopt;
          }
          header.composition_ms = ReadS24(payload.subspan(5, 3));
          header.payload_offset = 8;
        }
        break;
      case kExVideoCodedFramesX:
        header.packet = VideoPacket::kFrame;
        break;
      case kExVideoSequenceEnd:
        header.packet = VideoPacket::kSequenceEnd;
        break;
      default:
        break;
    }
    return header;
  }
  const uint8_t frame_type = first >> 4U;
  const uint8_t codec_id = first & 0x0fU;
  if (frame_type == kFrameTypeCommand) {
    return std::nullopt;
  }
  if (codec_id == kVideoCodecAvc) {
    header.codec = FlvVideoCodec::kAvc;
  } else if (codec_id == kVideoCodecHevc) {
    header.codec = FlvVideoCodec::kHevc;
  } else {
    return header;
  }
  header.known_codec = true;
  header.key_frame = frame_type == kFrameTypeKey;
  if (payload.size() < 5) {
    return std::nullopt;
  }
  header.payload_offset = 5;
  header.composition_ms = ReadS24(payload.subspan(2, 3));
  switch (payload[1]) {
    case kAvcSequenceHeader:
      header.packet = VideoPacket::kSequenceStart;
      break;
    case kAvcNalUnits:
      header.packet = VideoPacket::kFrame;
      break;
    case kAvcEndOfSequence:
      header.packet = VideoPacket::kSequenceEnd;
      break;
    default:
      break;
  }
  return header;
}

absl::Status FlvDemuxer::SetVideoConfig(FlvVideoCodec codec,
                                        std::span<const uint8_t> record) {
  Track& track = tracks_.at(kVideoIndex);
  const int32_t width = metadata_.has_value() && metadata_->width.has_value()
                            ? *metadata_->width
                            : 0;
  const int32_t height = metadata_.has_value() && metadata_->height.has_value()
                             ? *metadata_->height
                             : 0;
  LUX_ASSIGN_OR_RETURN(
      penumbra::StreamInfo info,
      BuildFlvVideoStream(codec, track.track_id, record, width, height));
  track.video_codec = codec;
  ApplyConfig(track, std::move(info));
  return absl::OkStatus();
}

void FlvDemuxer::FillVp9Size(Track& track, std::span<const uint8_t> frame) {
  auto* video = std::get_if<penumbra::VideoInfo>(&track.info.format);
  if (video == nullptr || video->coded_width != 0) {
    return;
  }
  const std::optional<std::pair<int32_t, int32_t>> size =
      ReadVp9KeyframeSize(frame);
  if (!size.has_value()) {
    return;
  }
  *video =
      codec::MakeVideoInfo(size->first, size->second, size->first, size->second,
                           penumbra::Rational::Of(1, 1), video->color);
}

absl::Status FlvDemuxer::HandleVideo(uint32_t raw_timestamp,
                                     const penumbra::SharedBytes& payload,
                                     uint64_t tag_offset) {
  Track& track = tracks_.at(kVideoIndex);
  if (track.unsupported) {
    return absl::OkStatus();
  }
  const std::optional<VideoHeader> header = ParseVideoHeader(payload.span());
  if (!header.has_value()) {
    return absl::OkStatus();
  }
  if (!header->known_codec) {
    track.unsupported = !track.configured;
    return absl::OkStatus();
  }
  if (header->packet == VideoPacket::kSequenceStart) {
    return SetVideoConfig(header->codec,
                          payload.span().subspan(header->payload_offset));
  }
  if (header->packet != VideoPacket::kFrame || !track.configured ||
      track.video_codec != header->codec) {
    return absl::OkStatus();
  }
  if (track.wait_for_key && !header->key_frame) {
    return absl::OkStatus();
  }
  const std::optional<penumbra::SharedBytes> body = payload.Slice(
      header->payload_offset, payload.size() - header->payload_offset);
  if (!body.has_value() || body->empty()) {
    return absl::OkStatus();
  }
  track.wait_for_key = false;
  if (header->codec == FlvVideoCodec::kVp9 && header->key_frame &&
      !track.announced) {
    FillVp9Size(track, body->span());
  }
  const int64_t dts = Unwrap(raw_timestamp);
  penumbra::EncodedSample sample;
  sample.track_id = track.track_id;
  sample.data = *body;
  sample.dts = Milliseconds(dts);
  sample.pts = Milliseconds(dts + header->composition_ms);
  sample.key_frame = header->key_frame;
  sample.discontinuity = std::exchange(track.discontinuity, false);
  sample.config_change = std::move(track.config_change);
  track.config_change = nullptr;
  if (header->key_frame) {
    RecordPoint(sample.pts.value, tag_offset, true);
  }
  PushVideo(track, std::move(sample));
  return absl::OkStatus();
}

void FlvDemuxer::PushVideo(Track& track, penumbra::EncodedSample sample) {
  if (!std::exchange(track.holding, true)) {
    track.held = std::move(sample);
    return;
  }
  penumbra::EncodedSample previous =
      std::exchange(track.held, std::move(sample));
  int64_t delta = track.held.dts.value - previous.dts.value;
  if (track.held.discontinuity || delta <= 0) {
    delta = track.last_duration_ms;
  } else {
    track.last_duration_ms = delta;
  }
  previous.duration = Milliseconds(delta);
  Emit(std::move(previous));
}

void FlvDemuxer::FlushHeld(Track& track) {
  if (!std::exchange(track.holding, false)) {
    return;
  }
  penumbra::EncodedSample sample = std::exchange(track.held, {});
  sample.duration = Milliseconds(track.last_duration_ms);
  Emit(std::move(sample));
}

void FlvDemuxer::Emit(penumbra::EncodedSample sample) {
  ++emitted_;
  if (announced_) {
    output_.OnSample(std::move(sample));
    return;
  }
  pending_.push_back(std::move(sample));
}

void FlvDemuxer::RecordPoint(int64_t time_ms, uint64_t tag_offset,
                             bool key_frame) {
  if (indexed_ || !seekable_ || time_ms < 0) {
    return;
  }
  if (!points_.empty()) {
    const SeekPoint& last = points_.back();
    const int64_t last_ms = last.time.InMicroseconds() / 1000;
    if (tag_offset <= last.byte_offset ||
        (!key_frame && time_ms < last_ms + kAudioPointSpacingMs)) {
      return;
    }
  }
  points_.push_back(
      SeekPoint{.time = penumbra::MediaTime::FromMicroseconds(time_ms * 1000),
                .byte_offset = tag_offset});
}

bool FlvDemuxer::LeftOutVideo() const {
  const Track& video = tracks_.at(kVideoIndex);
  return video.unsupported && !video.configured;
}

absl::Status FlvDemuxer::TryAnnounce(bool force) {
  if (announced_ || state_ != State::kTags) {
    return absl::OkStatus();
  }
  bool any = false;
  bool ready = true;
  bool unsupported = false;
  for (const Track& track : tracks_) {
    unsupported = unsupported || track.unsupported;
    if (track.configured) {
      any = true;
      const auto* video = std::get_if<penumbra::VideoInfo>(&track.info.format);
      if (video != nullptr && video->coded_width == 0 && !track.unsupported) {
        ready = false;
      }
    } else if (track.declared && !track.unsupported) {
      ready = false;
    }
  }
  if (!any) {
    if (!force) {
      return absl::OkStatus();
    }
    return unsupported ? codec::Unsupported("FLV stream codecs")
                       : codec::Corrupt("FLV has no playable stream");
  }
  if (!force && !origin_ms_.has_value()) {
    return absl::OkStatus();
  }
  ++tags_since_config_;
  if (!ready && !force && tags_since_config_ < kForcedAnnounceTags) {
    return absl::OkStatus();
  }
  if (!force && TailApplicable()) {
    BeginTail();
    return absl::OkStatus();
  }
  Announce();
  return absl::OkStatus();
}

void FlvDemuxer::Announce() {
  std::vector<penumbra::StreamInfo> infos;
  for (Track& track : tracks_) {
    if (track.configured && !track.unsupported) {
      infos.push_back(track.info);
      track.announced = true;
    }
  }
  output_.OnStreams(std::move(infos));
  announced_ = true;
  BuildSeekPoints();
  EmitSeekMap();
  std::vector<penumbra::EncodedSample> pending = std::move(pending_);
  pending_.clear();
  for (penumbra::EncodedSample& sample : pending) {
    output_.OnSample(std::move(sample));
  }
}

int64_t FlvDemuxer::IndexShiftMs() const {
  if (!metadata_.has_value() || !origin_ms_.has_value()) {
    return 0;
  }
  const auto first =
      std::ranges::find_if(metadata_->keyframes,
                           [](const auto& entry) { return entry.time_ms > 0; });
  if (first == metadata_->keyframes.end() ||
      first->time_ms * 2 <= *origin_ms_) {
    return 0;
  }
  return *origin_ms_;
}

void FlvDemuxer::BuildSeekPoints() {
  indexed_ = false;
  if (!seekable_) {
    points_.clear();
    return;
  }
  const SeekPoint start = {.time = penumbra::MediaTime::Zero(),
                           .byte_offset = first_tag_offset_};
  if (metadata_.has_value()) {
    const int64_t shift = IndexShiftMs();
    std::vector<SeekPoint> index;
    for (const FlvKeyframeEntry& entry : metadata_->keyframes) {
      if (entry.file_position < first_tag_offset_) {
        continue;
      }
      if (source_size_.has_value() && entry.file_position >= *source_size_) {
        break;
      }
      index.push_back(
          SeekPoint{.time = penumbra::MediaTime::FromMicroseconds(
                        std::max<int64_t>(entry.time_ms - shift, 0) * 1000),
                    .byte_offset = entry.file_position});
    }
    if (!index.empty()) {
      if (index.front().byte_offset > first_tag_offset_) {
        index.insert(index.begin(), start);
      }
      points_ = std::move(index);
      indexed_ = true;
      return;
    }
  }
  if (points_.empty() || points_.front().byte_offset > first_tag_offset_) {
    points_.insert(points_.begin(), start);
  }
}

void FlvDemuxer::EmitSeekMap() {
  penumbra::TimeDelta duration = penumbra::TimeDelta::Unknown();
  if (metadata_.has_value() && metadata_->duration_ms.has_value()) {
    duration =
        penumbra::TimeDelta::FromMicroseconds(*metadata_->duration_ms * 1000);
  } else if (tail_duration_ms_.has_value()) {
    duration = penumbra::TimeDelta::FromMicroseconds(*tail_duration_ms_ * 1000);
  }
  published_points_ = points_.size();
  output_.OnSeekMap(std::make_shared<FlvSeekMap>(points_, duration, seekable_));
}

bool FlvDemuxer::TailApplicable() const {
  if (tail_done_ || !seekable_ || ended_ || !source_size_.has_value()) {
    return false;
  }
  if (metadata_.has_value() && metadata_->duration_ms.has_value()) {
    return false;
  }
  return *source_size_ > first_tag_offset_ + kTagHeaderBytes +
                             kPreviousTagSizeBytes + kPreviousTagSizeBytes &&
         *source_size_ > queue_.StartOffset();
}

void FlvDemuxer::BeginTail() {
  resume_offset_ = queue_.StartOffset();
  state_ = State::kTailSize;
  const uint64_t size = source_size_.value_or(0);
  seek_request_ =
      size > kPreviousTagSizeBytes ? size - kPreviousTagSizeBytes : 0;
}

void FlvDemuxer::FinishTail(std::optional<int64_t> duration_ms) {
  if (duration_ms.has_value() && *duration_ms > 0) {
    tail_duration_ms_ = duration_ms;
  }
  tail_done_ = true;
  state_ = State::kTags;
  seek_request_ = resume_offset_;
}

FlvDemuxer::StepOutcome FlvDemuxer::StepTailSize() {
  if (queue_.size() < kPreviousTagSizeBytes) {
    if (!ended_) {
      return std::optional<StepResult>(
          NeedMore(kPreviousTagSizeBytes - queue_.size()));
    }
    FinishTail(std::nullopt);
    return std::optional<StepResult>();
  }
  const uint32_t previous = ReadU32(queue_.Peek(kPreviousTagSizeBytes));
  const uint64_t size = source_size_.value_or(0);
  if (size < kPreviousTagSizeBytes + first_tag_offset_ ||
      previous < kTagHeaderBytes ||
      previous > size - kPreviousTagSizeBytes - first_tag_offset_) {
    FinishTail(std::nullopt);
    return std::optional<StepResult>();
  }
  tail_tag_size_ = previous;
  state_ = State::kTailTag;
  seek_request_ = size - kPreviousTagSizeBytes - previous;
  return std::optional<StepResult>();
}

FlvDemuxer::StepOutcome FlvDemuxer::StepTailTag() {
  if (queue_.size() < kTagHeaderBytes) {
    if (!ended_) {
      return std::optional<StepResult>(
          NeedMore(kTagHeaderBytes - queue_.size()));
    }
    FinishTail(std::nullopt);
    return std::optional<StepResult>();
  }
  const std::vector<uint8_t> head = queue_.Peek(kTagHeaderBytes);
  const std::span<const uint8_t> head_bytes(head);
  const uint8_t type = head[0] & kTagTypeMask;
  const bool plausible =
      (type == kTagAudio || type == kTagVideo || type == kTagScript) &&
      ReadU24(head_bytes.subspan(1, 3)) == tail_tag_size_ - kTagHeaderBytes;
  if (!plausible) {
    FinishTail(std::nullopt);
    return std::optional<StepResult>();
  }
  const uint32_t raw = (static_cast<uint32_t>(head[7]) << 24U) |
                       ReadU24(head_bytes.subspan(4, 3));
  const auto origin = static_cast<uint32_t>(origin_ms_.value_or(0));
  FinishTail(static_cast<int32_t>(raw - origin));
  return std::optional<StepResult>();
}

absl::StatusOr<uint64_t> FlvDemuxer::Seek(const SeekPoint& point) {
  if (!seekable_ || !announced_) {
    return absl::FailedPreconditionError("FLV source cannot seek");
  }
  if (std::ranges::none_of(points_, [&point](const SeekPoint& candidate) {
        return candidate == point;
      })) {
    return absl::InvalidArgumentError("seek point is not in the seek map");
  }
  queue_.Reset(point.byte_offset);
  ended_ = false;
  failure_ = absl::OkStatus();
  state_ = State::kTags;
  seek_request_.reset();
  pending_.clear();
  emitted_ = 0;
  for (Track& track : tracks_) {
    track.held = {};
    track.holding = false;
    track.discontinuity = true;
  }
  tracks_.at(kVideoIndex).wait_for_key = true;
  const int64_t milliseconds =
      (point.time.InMicroseconds() / 1000) + origin_ms_.value_or(0);
  cursor_ms_ = milliseconds;
  last_raw_ = static_cast<uint32_t>(milliseconds);
  return point.byte_offset;
}

void FlvDemuxer::Reset(uint64_t offset) {
  queue_.Reset(offset);
  ended_ = false;
  failure_ = absl::OkStatus();
  state_ = offset == 0 ? State::kHeader : State::kTags;
  first_tag_offset_ = offset;
  ResetTracks();
  metadata_.reset();
  announced_ = false;
  tags_since_config_ = 0;
  emitted_ = 0;
  pending_.clear();
  origin_ms_.reset();
  cursor_ms_.reset();
  points_.clear();
  indexed_ = false;
  published_points_ = 0;
  seek_request_.reset();
  tail_done_ = false;
  tail_duration_ms_.reset();
}

void FlvDemuxer::ResetTracks() {
  for (size_t index = 0; index < tracks_.size(); ++index) {
    Track track;
    track.track_id = static_cast<uint32_t>(index) + 1;
    track.declared = true;
    track.wait_for_key = index == kVideoIndex;
    tracks_.at(index) = std::move(track);
  }
}

}
