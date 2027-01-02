#include "umbra/pipeline/interstitial_splicer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/live_timeline.h"
#include "umbra/pipeline/media_events.h"
#include "umbra/pipeline/producer_clock.h"
#include "umbra/pipeline/sample_ledger.h"
#include "umbra/pipeline/sample_rendition.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/tracks.h"

namespace umbra::pipeline {
namespace {

constexpr std::int64_t kUnknownUs = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t kFarUs = std::numeric_limits<std::int64_t>::max() / 4;

bool Known(std::int64_t micros) { return micros != kUnknownUs; }

std::int64_t MicrosOf(const penumbra::Timestamp& timestamp) {
  const std::optional<penumbra::MediaTime> time =
      penumbra::ToMediaTime(timestamp, penumbra::Rounding::kNearest);
  if (!time.has_value() || !time->is_finite()) {
    return kUnknownUs;
  }
  return time->InMicroseconds();
}

penumbra::Timestamp Shifted(penumbra::Timestamp timestamp,
                            std::int64_t shift_us) {
  if (!timestamp.is_known() || shift_us == 0) {
    return timestamp;
  }
  const std::optional<std::int64_t> ticks =
      penumbra::Rescale(shift_us, penumbra::kMicrosecondTimeBase,
                        timestamp.time_base, penumbra::Rounding::kNearest);
  if (ticks.has_value()) {
    timestamp.value += *ticks;
  }
  return timestamp;
}

void AddTrim(penumbra::Timestamp& trim, const penumbra::Timestamp& time_base,
             std::int64_t extra_us) {
  if (extra_us <= 0) {
    return;
  }
  if (!trim.is_known()) {
    trim = {.value = 0, .time_base = time_base.time_base};
  }
  trim = Shifted(trim, extra_us);
}

std::int64_t DurationUs(const penumbra::EncodedSample& sample) {
  const std::int64_t duration = MicrosOf(sample.duration);
  return Known(duration) ? duration : 0;
}

std::int64_t PresentationUs(const penumbra::EncodedSample& sample) {
  const std::int64_t pts = MicrosOf(sample.pts);
  return Known(pts) ? pts : MicrosOf(sample.dts);
}

std::string Describe(const base::ErrorDetail& detail) {
  std::string text = absl::StrCat("error ", static_cast<int>(detail.code));
  for (const auto& [key, value] : detail.context) {
    absl::StrAppend(&text, " ", key, "=", value);
  }
  return text;
}

struct Entry {
  penumbra::EncodedSample sample;
  std::shared_ptr<const SampleRendition> rendition;
};

struct Lane {
  std::deque<Entry> queue;
  bool eos = false;
  std::size_t outstanding = 0;
  bool seen = false;
  std::int64_t first_us = kUnknownUs;
  std::int64_t last_end_us = kUnknownUs;
};

enum class Phase : std::uint8_t { kPrimary, kBreak, kResume };

enum class Produced : std::uint8_t { kSample, kAdvanced, kBlocked, kEnded };

struct Flow {
  std::uint32_t id = 0;
  penumbra::StreamType type = penumbra::StreamType::kVideo;
  bool lead = false;
  std::size_t requested = 0;
  bool eos_sent = false;
  Phase phase = Phase::kPrimary;
  std::size_t break_index = 0;
  std::size_t asset = 0;
  std::int64_t shift_us = 0;
  std::int64_t passed_us = kUnknownUs;
  std::int64_t trim_start_us = 0;
  std::deque<Entry> ready;
  std::shared_ptr<const penumbra::StreamInfo> primary_config;
  bool announce_primary = false;
  bool discontinuity_next = false;
  bool asset_started = false;
};

struct Rewrite {
  std::shared_ptr<const penumbra::StreamInfo> original;
  std::shared_ptr<const penumbra::StreamInfo> rewritten;
};

enum class AssetState : std::uint8_t {
  kPending,
  kOpening,
  kLoading,
  kReady,
  kFailed,
};

class AssetSink final : public SampleSink {
 public:
  struct Hooks {
    std::function<void(const SourceDescription&)> opened;
    std::function<void(const base::ErrorDetail&)> open_failed;
    std::function<void(penumbra::SeekTicket, std::uint32_t,
                       std::vector<penumbra::EncodedSample>)>
        samples;
    std::function<void(penumbra::SeekTicket, std::uint32_t)> end;
    std::function<void(const base::ErrorDetail&)> error;
    std::function<std::optional<AdaptationLimits>(penumbra::SeekTicket)> limits;
    std::function<std::optional<std::int64_t>()> forward_goal;
    std::function<std::optional<std::int64_t>()> resume_goal;
    std::function<std::optional<std::uint64_t>(penumbra::StreamType)>
        byte_budget;
  };

  explicit AssetSink(Hooks hooks) : hooks_(std::move(hooks)) {}

  [[nodiscard]] std::optional<AdaptationLimits> AdaptationLimitsFor(
      penumbra::SeekTicket ticket) override {
    return hooks_.limits ? hooks_.limits(ticket) : std::nullopt;
  }
  [[nodiscard]] std::optional<std::int64_t> EffectiveForwardGoalMs() override {
    return hooks_.forward_goal ? hooks_.forward_goal() : std::nullopt;
  }
  [[nodiscard]] std::optional<std::int64_t> EffectiveResumeGoalMs() override {
    return hooks_.resume_goal ? hooks_.resume_goal() : std::nullopt;
  }
  [[nodiscard]] std::optional<std::uint64_t> EffectiveByteBudget(
      penumbra::StreamType type) override {
    return hooks_.byte_budget ? hooks_.byte_budget(type) : std::nullopt;
  }
  void OnOpened(SourceDescription description) override {
    hooks_.opened(description);
  }
  void OnOpenFailed(base::ErrorDetail detail) override {
    hooks_.open_failed(detail);
  }
  void OnDurationChanged(penumbra::MediaTime duration) override {
    static_cast<void>(duration);
  }
  void OnSamples(penumbra::SeekTicket ticket, std::uint32_t track_id,
                 std::vector<penumbra::EncodedSample> samples) override {
    hooks_.samples(ticket, track_id, std::move(samples));
  }
  void OnEndOfStream(penumbra::SeekTicket ticket,
                     std::uint32_t track_id) override {
    hooks_.end(ticket, track_id);
  }
  void OnSourceError(base::ErrorDetail detail) override {
    hooks_.error(detail);
  }

 private:
  Hooks hooks_;
};

struct Asset {
  SpliceAssetSpec spec;
  AssetState state = AssetState::kPending;
  std::unique_ptr<SampleSource> source;
  std::shared_ptr<AssetSink> sink;
  std::uint64_t ticket = 0;
  std::int64_t duration_us = kUnknownUs;
  std::int64_t origin_us = 0;
  std::int64_t emitted_us = 0;
  std::map<std::uint32_t, std::uint32_t> track_map;
  std::map<std::uint32_t, Lane> lanes;
  std::map<std::uint32_t, std::shared_ptr<const penumbra::StreamInfo>>
      described;
  std::vector<Rewrite> rewrites;
};

struct BreakData {
  SpliceBreak spec;
  std::int64_t start_us = 0;
  std::int64_t resume_offset_us = 0;
  std::int64_t limit_us = kUnknownUs;
  SpliceStage stage = SpliceStage::kExpected;
  std::vector<SpliceAssetSpec> specs;
  std::vector<Asset> assets;
  std::int64_t ps_us = kUnknownUs;
  std::int64_t total_us = kUnknownUs;
  std::int64_t resume_us = kUnknownUs;
  bool resume_decided = false;
  bool actual = false;
  bool released = false;
};

enum class AssetStep : std::uint8_t { kReady, kSkip, kBlocked };

constexpr std::size_t kLowWaterDivisor = 2;

}

class InterstitialSplicer::Impl : public std::enable_shared_from_this<Impl> {
 public:
  Impl(std::unique_ptr<SampleSource> primary, SpliceOptions options)
      : primary_source_(std::move(primary)), options_(std::move(options)) {
    options_.batch_samples = std::max<std::size_t>(options_.batch_samples, 2);
  }

  class PrimarySink;

  void Open(std::shared_ptr<SampleSink> sink);
  void RequestSamples(penumbra::SeekTicket ticket, std::uint32_t track_id,
                      std::size_t max_samples);
  SeekPoint ResolveSeek(penumbra::MediaTime position, SeekMode mode,
                        FastSeekSnap snap) const;
  bool ResolveSeekByScanning(penumbra::MediaTime position, FastSeekSnap snap,
                             std::function<void(SeekPoint)> resolved);
  void Seek(penumbra::SeekTicket ticket, penumbra::MediaTime decode_position);
  bool RestartTrack(penumbra::SeekTicket ticket, std::uint32_t track_id,
                    const TrackRestart& window);
  std::optional<absl::Time> DateAt(penumbra::MediaTime position) const;
  void SetMediaLoading(bool enabled);
  void Close();

  absl::Status Expect(SpliceBreak spliced);
  absl::Status Resolve(std::string_view id,
                       std::vector<SpliceAssetSpec> assets);
  absl::Status Cancel(std::string_view id);
  void SetLanguages(std::string audio, std::string text);
  std::vector<SpliceBreakState> Breaks() const;

  SampleSource& Primary() { return *primary_source_; }
  const SampleSource& Primary() const { return *primary_source_; }
  SampleSink* Upper() const { return upper_.get(); }

  void PrimaryOpened(SourceDescription description);
  void PrimaryOpenFailed(base::ErrorDetail detail);
  void PrimaryDuration(penumbra::MediaTime duration);
  void PrimarySeekable(std::optional<SeekableRange> range);
  void PrimarySamples(penumbra::SeekTicket ticket, std::uint32_t track_id,
                      std::vector<penumbra::EncodedSample> samples,
                      SampleRenditions renditions);
  void PrimaryEnd(penumbra::SeekTicket ticket, std::uint32_t track_id);
  std::optional<penumbra::MediaTime> PrimaryPosition(
      penumbra::SeekTicket ticket) const;

 private:
  enum class Emission : std::uint8_t { kEmitted, kBlocked, kBoundary };

  struct Located {
    bool in_break = false;
    std::size_t index = 0;
    std::int64_t shift_us = 0;
    std::int64_t ps_us = 0;
  };

  struct Resolved {
    std::int64_t decode_us = kUnknownUs;
    std::int64_t presentation_us = kUnknownUs;
    std::int64_t shift_us = 0;
    bool replay = false;
    std::size_t index = 0;
  };

  Flow* FindFlow(std::uint32_t id);
  Lane* PrimaryLane(std::uint32_t id);
  BreakData* NextBreak(Flow& flow);
  void Pump();
  void PumpFlow(Flow& flow, bool& progressed);
  bool EmitReady(Flow& flow);
  Produced ProduceOne(Flow& flow);
  Produced ProducePrimary(Flow& flow);
  Produced ProduceBreak(Flow& flow);
  AssetStep PrepareAsset(Flow& flow, BreakData& spliced);
  static std::optional<std::uint32_t> NativeTrack(const Flow& flow,
                                                  const Asset& asset);
  Emission EmitAssetSample(Flow& flow, BreakData& spliced, Asset& asset,
                           std::uint32_t native);
  Produced ProduceResume(Flow& flow);
  static bool DecideResume(Flow& flow, BreakData& spliced, Lane& lane);
  static void DropBeforeResume(Flow& flow, const BreakData& spliced,
                               Lane& lane);
  Produced CutPrimary(Flow& flow, BreakData& spliced);
  bool EnterBreak(Flow& flow, BreakData& spliced);
  void EndAssetForFlow(Flow& flow, BreakData& spliced);
  void LeaveBreak(Flow& flow, BreakData& spliced);
  void FinishBreak(BreakData& spliced);
  void ReleaseFinished();
  static void ReleaseAssets(BreakData& spliced);
  void Replenish(Lane& lane, SampleSource& source, std::uint64_t ticket,
                 std::uint32_t native_id) const;
  void ReplenishPrimary(const Flow& flow);
  static void NoteConfig(Flow& flow, const Entry& entry);
  void ForwardAssetSinkQueries(AssetSink::Hooks& hooks);
  void OpenAsset(BreakData& spliced, std::size_t index);
  void OpenAssets();
  void FailAsset(BreakData& spliced, std::size_t index, std::string message);
  void CheckAssetReady(BreakData& spliced, std::size_t index);
  void AssetOpened(BreakData* spliced, std::size_t index,
                   const SourceDescription& description);
  void AssetSamples(BreakData* spliced, std::size_t index,
                    penumbra::SeekTicket ticket, std::uint32_t track_id,
                    std::vector<penumbra::EncodedSample> samples);
  void AssetError(BreakData& spliced, std::size_t index,
                  const base::ErrorDetail& detail);
  void AssetEnd(BreakData* spliced, std::size_t index,
                penumbra::SeekTicket ticket, std::uint32_t track_id);
  static void ResetBreakForSeek(BreakData& spliced);
  void SkipPlayedBreak(BreakData& spliced, std::size_t index);
  std::size_t ClassifyBreaks(const Resolved& target);
  void ResetFlows(std::size_t first_ahead, std::int64_t shift_us);
  Resolved SeekTarget(penumbra::MediaTime decode_position) const;
  void MapAssetTracks(Asset& asset, const SourceDescription& description);
  void SelectAssetLanguage(Asset& asset, const SourceDescription& description);
  static std::shared_ptr<const penumbra::StreamInfo> Rewritten(
      Asset& asset, const std::shared_ptr<const penumbra::StreamInfo>& original,
      std::uint32_t primary_id);
  static std::int64_t PredictedTotal(const BreakData& spliced);
  static std::int64_t TotalOf(const BreakData& spliced);
  static std::int64_t ShiftAfter(const BreakData& spliced);
  static std::int64_t BaseOf(const BreakData& spliced, std::size_t index);
  static std::int64_t AssetDuration(const BreakData& spliced,
                                    std::size_t index);
  static bool Occupies(const BreakData& spliced);
  static std::int64_t StartOf(const BreakData& spliced, std::int64_t shift_us);
  Located Locate(std::int64_t time_us) const;
  std::int64_t ShiftBefore(std::size_t index) const;
  std::int64_t ResumeClamp(std::int64_t primary_us, std::int64_t time_us) const;
  void Notify(SpliceEventType type, const BreakData& spliced,
              std::size_t asset_index, std::string message = {}) const;
  void UpdateDuration();
  SourceDescription Mapped() const;
  static void BuildAssets(BreakData& spliced);
  void ResetLanes();
  std::size_t IndexOf(const BreakData& spliced) const;

  std::unique_ptr<SampleSource> primary_source_;
  SpliceOptions options_;
  std::shared_ptr<SampleSink> upper_;
  std::shared_ptr<PrimarySink> primary_sink_;
  SourceDescription description_;
  bool opened_ = false;
  bool closed_ = false;
  bool media_loading_ = true;
  bool pumping_ = false;
  bool repump_ = false;
  std::uint64_t generation_ = 1;
  penumbra::SeekTicket ticket_ = 0;
  std::vector<Flow> flows_;
  std::map<std::uint32_t, Lane> primary_lanes_;
  std::vector<std::unique_ptr<BreakData>> breaks_;
  std::string audio_language_;
  std::string text_language_;
  penumbra::MediaTime primary_duration_ = penumbra::MediaTime::Unknown();
  penumbra::MediaTime reported_duration_ = penumbra::MediaTime::Unknown();
  mutable Resolved last_resolved_;
};

class InterstitialSplicer::Impl::PrimarySink final : public SampleSink {
 public:
  explicit PrimarySink(std::weak_ptr<Impl> owner) : owner_(std::move(owner)) {}

  [[nodiscard]] std::optional<penumbra::MediaTime> PlaybackPosition(
      penumbra::SeekTicket ticket) const override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner == nullptr ? std::nullopt : owner->PrimaryPosition(ticket);
  }
  [[nodiscard]] std::optional<double> PlaybackRate(
      penumbra::SeekTicket ticket) const override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner == nullptr || owner->Upper() == nullptr
               ? std::nullopt
               : owner->Upper()->PlaybackRate(ticket);
  }
  [[nodiscard]] bool TakeBufferStarvation(
      penumbra::SeekTicket ticket) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner != nullptr && owner->Upper() != nullptr &&
           owner->Upper()->TakeBufferStarvation(ticket);
  }
  [[nodiscard]] std::optional<AdaptationLimits> AdaptationLimitsFor(
      penumbra::SeekTicket ticket) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner == nullptr || owner->Upper() == nullptr
               ? std::nullopt
               : owner->Upper()->AdaptationLimitsFor(ticket);
  }
  [[nodiscard]] std::optional<AdaptationLimits> StartupAdaptationLimits()
      override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner == nullptr || owner->Upper() == nullptr
               ? std::nullopt
               : owner->Upper()->StartupAdaptationLimits();
  }
  [[nodiscard]] bool OnOutputSelected(penumbra::MediaTime duration) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner != nullptr && owner->Upper() != nullptr &&
           owner->Upper()->OnOutputSelected(duration);
  }

  [[nodiscard]] std::optional<std::int64_t> EffectiveForwardGoalMs() override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner == nullptr || owner->Upper() == nullptr
               ? std::nullopt
               : owner->Upper()->EffectiveForwardGoalMs();
  }
  [[nodiscard]] std::optional<std::int64_t> EffectiveResumeGoalMs() override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner == nullptr || owner->Upper() == nullptr
               ? std::nullopt
               : owner->Upper()->EffectiveResumeGoalMs();
  }
  [[nodiscard]] std::optional<std::uint64_t> EffectiveByteBudget(
      penumbra::StreamType type) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner == nullptr || owner->Upper() == nullptr
               ? std::nullopt
               : owner->Upper()->EffectiveByteBudget(type);
  }
  void OnOpened(SourceDescription description) override {
    if (const std::shared_ptr<Impl> owner = owner_.lock()) {
      owner->PrimaryOpened(std::move(description));
    }
  }
  void OnOpenFailed(base::ErrorDetail detail) override {
    if (const std::shared_ptr<Impl> owner = owner_.lock()) {
      owner->PrimaryOpenFailed(std::move(detail));
    }
  }
  void OnTracksChanged(
      const std::vector<umbra::player::AudioTrack>& audio,
      const std::vector<umbra::player::VideoTrack>& video) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    if (owner != nullptr && owner->Upper() != nullptr) {
      owner->Upper()->OnTracksChanged(audio, video);
    }
  }
  void OnDurationChanged(penumbra::MediaTime duration) override {
    if (const std::shared_ptr<Impl> owner = owner_.lock()) {
      owner->PrimaryDuration(duration);
    }
  }
  void OnSeekableRangeChanged(std::optional<SeekableRange> range) override {
    if (const std::shared_ptr<Impl> owner = owner_.lock()) {
      owner->PrimarySeekable(range);
    }
  }
  void OnLiveTimelineChanged(std::optional<LiveTimeline> timeline) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    if (owner != nullptr && owner->Upper() != nullptr) {
      owner->Upper()->OnLiveTimelineChanged(timeline);
    }
  }
  void OnProducerReference(const ProducerReference& reference) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    if (owner != nullptr && owner->Upper() != nullptr) {
      owner->Upper()->OnProducerReference(reference);
    }
  }
  void OnSamples(penumbra::SeekTicket ticket, std::uint32_t track_id,
                 std::vector<penumbra::EncodedSample> samples) override {
    if (const std::shared_ptr<Impl> owner = owner_.lock()) {
      owner->PrimarySamples(ticket, track_id, std::move(samples), {});
    }
  }
  [[nodiscard]] bool WantsRenditionProvenance() const override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    return owner != nullptr && owner->Upper() != nullptr &&
           owner->Upper()->WantsRenditionProvenance();
  }
  void OnSamplesWithRenditions(penumbra::SeekTicket ticket,
                               std::uint32_t track_id,
                               std::vector<penumbra::EncodedSample> samples,
                               SampleRenditions renditions) override {
    if (const std::shared_ptr<Impl> owner = owner_.lock()) {
      owner->PrimarySamples(ticket, track_id, std::move(samples), renditions);
    }
  }
  void OnEndOfStream(penumbra::SeekTicket ticket,
                     std::uint32_t track_id) override {
    if (const std::shared_ptr<Impl> owner = owner_.lock()) {
      owner->PrimaryEnd(ticket, track_id);
    }
  }
  void OnMediaDelivered(penumbra::SeekTicket ticket, std::uint32_t track_id,
                        const DeliveredMedia& media) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    if (owner != nullptr && owner->Upper() != nullptr) {
      owner->Upper()->OnMediaDelivered(ticket, track_id, media);
    }
  }
  void OnRenditionCap(penumbra::SeekTicket ticket,
                      const std::optional<RenditionCap>& cap) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    if (owner != nullptr && owner->Upper() != nullptr) {
      owner->Upper()->OnRenditionCap(ticket, cap);
    }
  }
  void OnSourceError(base::ErrorDetail detail) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    if (owner != nullptr && owner->Upper() != nullptr) {
      owner->Upper()->OnSourceError(std::move(detail));
    }
  }
  void OnConnectionChanged(std::optional<ConnectionLoss> loss) override {
    const std::shared_ptr<Impl> owner = owner_.lock();
    if (owner != nullptr && owner->Upper() != nullptr) {
      owner->Upper()->OnConnectionChanged(loss);
    }
  }

 private:
  std::weak_ptr<Impl> owner_;
};

void InterstitialSplicer::Impl::Open(std::shared_ptr<SampleSink> sink) {
  upper_ = std::move(sink);
  primary_sink_ = std::make_shared<PrimarySink>(weak_from_this());
  primary_source_->Open(primary_sink_);
}

Flow* InterstitialSplicer::Impl::FindFlow(std::uint32_t id) {
  const auto found = std::ranges::find(flows_, id, &Flow::id);
  return found == flows_.end() ? nullptr : &*found;
}

Lane* InterstitialSplicer::Impl::PrimaryLane(std::uint32_t id) {
  const auto found = primary_lanes_.find(id);
  return found == primary_lanes_.end() ? nullptr : &found->second;
}

std::size_t InterstitialSplicer::Impl::IndexOf(const BreakData& spliced) const {
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    if (breaks_[index].get() == &spliced) {
      return index;
    }
  }
  return breaks_.size();
}

void InterstitialSplicer::Impl::PrimaryOpened(SourceDescription description) {
  if (closed_) {
    return;
  }
  description_ = std::move(description);
  primary_duration_ = description_.duration;
  flows_.clear();
  primary_lanes_.clear();
  bool lead_chosen = false;
  for (const penumbra::StreamConfig& stream : description_.streams) {
    Flow flow;
    flow.id = stream.info.track_id;
    flow.type = stream.info.type();
    flow.primary_config =
        std::make_shared<const penumbra::StreamInfo>(stream.info);
    flows_.push_back(std::move(flow));
    primary_lanes_[stream.info.track_id];
  }
  for (Flow& flow : flows_) {
    if (flow.type == penumbra::StreamType::kVideo) {
      flow.lead = true;
      lead_chosen = true;
      break;
    }
  }
  if (!lead_chosen && !flows_.empty()) {
    flows_.front().lead = true;
  }
  opened_ = true;
  SourceDescription mapped = Mapped();
  reported_duration_ = mapped.duration;
  if (upper_ != nullptr) {
    upper_->OnOpened(std::move(mapped));
  }
  OpenAssets();
}

void InterstitialSplicer::Impl::PrimaryOpenFailed(base::ErrorDetail detail) {
  if (upper_ != nullptr) {
    upper_->OnOpenFailed(std::move(detail));
  }
}

void InterstitialSplicer::Impl::PrimaryDuration(penumbra::MediaTime duration) {
  primary_duration_ = duration;
  description_.duration = duration;
  if (!opened_) {
    if (upper_ != nullptr) {
      upper_->OnDurationChanged(duration);
    }
    return;
  }
  UpdateDuration();
}

void InterstitialSplicer::Impl::PrimarySeekable(
    std::optional<SeekableRange> range) {
  description_.seekable_range = range;
  if (upper_ == nullptr) {
    return;
  }
  upper_->OnSeekableRangeChanged(Mapped().seekable_range);
}

SourceDescription InterstitialSplicer::Impl::Mapped() const {
  SourceDescription mapped = description_;
  std::int64_t total_shift = 0;
  for (const auto& spliced : breaks_) {
    if (Occupies(*spliced)) {
      total_shift += ShiftAfter(*spliced);
    }
  }
  const penumbra::TimeDelta delta =
      penumbra::TimeDelta::FromMicroseconds(total_shift);
  if (primary_duration_.is_finite()) {
    mapped.duration = primary_duration_ + delta;
  }
  if (mapped.seekable_range.has_value() &&
      mapped.seekable_range->end.is_finite()) {
    mapped.seekable_range->end = mapped.seekable_range->end + delta;
  }
  return mapped;
}

void InterstitialSplicer::Impl::UpdateDuration() {
  if (!opened_ || upper_ == nullptr || closed_) {
    return;
  }
  const SourceDescription mapped = Mapped();
  if (mapped.duration.is_finite() && mapped.duration != reported_duration_) {
    reported_duration_ = mapped.duration;
    upper_->OnDurationChanged(mapped.duration);
  }
  if (mapped.seekable_range.has_value()) {
    upper_->OnSeekableRangeChanged(mapped.seekable_range);
  }
}

void InterstitialSplicer::Impl::PrimarySamples(
    penumbra::SeekTicket ticket, std::uint32_t track_id,
    std::vector<penumbra::EncodedSample> samples, SampleRenditions renditions) {
  Lane* lane = PrimaryLane(track_id);
  if (lane == nullptr || ticket != ticket_ || closed_) {
    return;
  }
  const bool provenance = renditions.size() == samples.size();
  for (std::size_t index = 0; index < samples.size(); ++index) {
    Entry entry;
    entry.sample = std::move(samples[index]);
    if (provenance) {
      entry.rendition = renditions[index];
    }
    const std::int64_t start = PresentationUs(entry.sample);
    if (Known(start)) {
      const std::int64_t end = start + DurationUs(entry.sample);
      lane->last_end_us = std::max(lane->last_end_us, end);
    }
    lane->queue.push_back(std::move(entry));
  }
  lane->seen = true;
  lane->outstanding -= std::min(lane->outstanding, samples.size());
  Pump();
}

void InterstitialSplicer::Impl::PrimaryEnd(penumbra::SeekTicket ticket,
                                           std::uint32_t track_id) {
  Lane* lane = PrimaryLane(track_id);
  if (lane == nullptr || ticket != ticket_ || closed_) {
    return;
  }
  lane->eos = true;
  lane->outstanding = 0;
  Pump();
}

std::optional<penumbra::MediaTime> InterstitialSplicer::Impl::PrimaryPosition(
    penumbra::SeekTicket ticket) const {
  if (upper_ == nullptr) {
    return std::nullopt;
  }
  const std::optional<penumbra::MediaTime> position =
      upper_->PlaybackPosition(ticket);
  if (!position.has_value() || !position->is_finite()) {
    return position;
  }
  const Located located = Locate(position->InMicroseconds());
  if (located.in_break) {
    return std::nullopt;
  }
  return penumbra::MediaTime::FromMicroseconds(position->InMicroseconds() -
                                               located.shift_us);
}

void InterstitialSplicer::Impl::RequestSamples(penumbra::SeekTicket ticket,
                                               std::uint32_t track_id,
                                               std::size_t max_samples) {
  if (closed_) {
    return;
  }
  if (ticket != ticket_) {
    ticket_ = ticket;
    ResetLanes();
  }
  Flow* flow = FindFlow(track_id);
  if (flow == nullptr) {
    return;
  }
  flow->requested += max_samples;
  Pump();
}

void InterstitialSplicer::Impl::ResetLanes() {
  for (auto& [id, lane] : primary_lanes_) {
    lane = Lane{};
  }
}

void InterstitialSplicer::Impl::Pump() {
  if (closed_ || !opened_) {
    return;
  }
  if (pumping_) {
    repump_ = true;
    return;
  }
  pumping_ = true;
  do {
    repump_ = false;
    bool progressed = true;
    while (progressed && !closed_) {
      progressed = false;
      for (std::size_t index = 0; index < flows_.size() && !closed_; ++index) {
        PumpFlow(flows_[index], progressed);
      }
    }
  } while (repump_ && !closed_);
  pumping_ = false;
}

void InterstitialSplicer::Impl::PumpFlow(Flow& flow, bool& progressed) {
  while (!closed_) {
    const std::uint64_t generation = generation_;
    bool ended = false;
    while (flow.ready.size() < flow.requested) {
      const Produced produced = ProduceOne(flow);
      if (produced == Produced::kSample || produced == Produced::kAdvanced) {
        progressed = true;
        continue;
      }
      ended = produced == Produced::kEnded;
      break;
    }
    const bool emitted = EmitReady(flow);
    if (generation != generation_ || closed_) {
      return;
    }
    if (emitted) {
      progressed = true;
      continue;
    }
    if (ended && flow.ready.empty() && flow.requested > 0 && !flow.eos_sent) {
      flow.eos_sent = true;
      progressed = true;
      if (upper_ != nullptr) {
        upper_->OnEndOfStream(ticket_, flow.id);
      }
    }
    return;
  }
}

bool InterstitialSplicer::Impl::EmitReady(Flow& flow) {
  const std::size_t count = std::min(flow.ready.size(), flow.requested);
  if (count == 0 || upper_ == nullptr) {
    return false;
  }
  std::vector<penumbra::EncodedSample> samples;
  std::vector<std::shared_ptr<const SampleRendition>> renditions;
  samples.reserve(count);
  renditions.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    samples.push_back(std::move(flow.ready.front().sample));
    renditions.push_back(std::move(flow.ready.front().rendition));
    flow.ready.pop_front();
  }
  flow.requested -= count;
  const std::shared_ptr<SampleSink> upper = upper_;
  if (upper->WantsRenditionProvenance()) {
    upper->OnSamplesWithRenditions(ticket_, flow.id, std::move(samples),
                                   renditions);
  } else {
    upper->OnSamples(ticket_, flow.id, std::move(samples));
  }
  return true;
}

Produced InterstitialSplicer::Impl::ProduceOne(Flow& flow) {
  switch (flow.phase) {
    case Phase::kPrimary:
      return ProducePrimary(flow);
    case Phase::kBreak:
      return ProduceBreak(flow);
    case Phase::kResume:
      return ProduceResume(flow);
  }
  return Produced::kBlocked;
}

BreakData* InterstitialSplicer::Impl::NextBreak(Flow& flow) {
  while (flow.break_index < breaks_.size() &&
         breaks_[flow.break_index]->stage == SpliceStage::kCancelled) {
    ++flow.break_index;
  }
  return flow.break_index < breaks_.size() ? breaks_[flow.break_index].get()
                                           : nullptr;
}

void InterstitialSplicer::Impl::Replenish(Lane& lane, SampleSource& source,
                                          std::uint64_t ticket,
                                          std::uint32_t native_id) const {
  const std::size_t low = options_.batch_samples / kLowWaterDivisor;
  if (lane.eos || lane.outstanding > 0 || lane.queue.size() >= low) {
    return;
  }
  lane.outstanding = options_.batch_samples;
  source.RequestSamples(ticket, native_id, options_.batch_samples);
}

void InterstitialSplicer::Impl::ReplenishPrimary(const Flow& flow) {
  Lane* lane = PrimaryLane(flow.id);
  if (lane != nullptr) {
    Replenish(*lane, *primary_source_, ticket_, flow.id);
  }
}

void InterstitialSplicer::Impl::NoteConfig(Flow& flow, const Entry& entry) {
  if (entry.sample.config_change != nullptr) {
    flow.primary_config = entry.sample.config_change;
  }
}

Produced InterstitialSplicer::Impl::ProducePrimary(Flow& flow) {
  ReplenishPrimary(flow);
  Lane& lane = primary_lanes_[flow.id];
  BreakData* spliced = NextBreak(flow);
  if (lane.queue.empty()) {
    if (!lane.eos) {
      return Produced::kBlocked;
    }
    const bool at_end =
        spliced != nullptr &&
        (!Known(lane.last_end_us) || spliced->start_us >= lane.last_end_us);
    return at_end ? CutPrimary(flow, *spliced) : Produced::kEnded;
  }
  Entry& front = lane.queue.front();
  const std::int64_t start = PresentationUs(front.sample);
  const std::int64_t duration = DurationUs(front.sample);
  std::int64_t straddle_us = 0;
  if (spliced != nullptr && Known(start)) {
    if (start >= spliced->start_us) {
      return CutPrimary(flow, *spliced);
    }
    if (flow.type == penumbra::StreamType::kAudio &&
        start + duration > spliced->start_us) {
      if (spliced->stage == SpliceStage::kExpected) {
        return Produced::kBlocked;
      }
      straddle_us = start + duration - spliced->start_us;
    }
  }
  Entry entry = std::move(front);
  lane.queue.pop_front();
  NoteConfig(flow, entry);
  penumbra::EncodedSample& sample = entry.sample;
  sample.pts = Shifted(sample.pts, flow.shift_us);
  sample.dts = Shifted(sample.dts, flow.shift_us);
  if (flow.announce_primary) {
    flow.announce_primary = false;
    if (flow.primary_config != nullptr) {
      sample.config_change = flow.primary_config;
    }
  }
  if (flow.discontinuity_next) {
    flow.discontinuity_next = false;
    sample.discontinuity = true;
  }
  if (flow.trim_start_us > 0) {
    AddTrim(sample.trim_start, sample.pts, flow.trim_start_us);
    flow.trim_start_us = 0;
  }
  if (straddle_us > 0) {
    AddTrim(sample.trim_end, sample.pts, straddle_us);
  }
  if (Known(start)) {
    flow.passed_us = std::max(flow.passed_us, start);
  }
  flow.ready.push_back(std::move(entry));
  return Produced::kSample;
}

Produced InterstitialSplicer::Impl::CutPrimary(Flow& flow, BreakData& spliced) {
  if (spliced.stage == SpliceStage::kExpected) {
    return Produced::kBlocked;
  }
  return EnterBreak(flow, spliced) ? Produced::kAdvanced : Produced::kBlocked;
}

bool InterstitialSplicer::Impl::EnterBreak(Flow& flow, BreakData& spliced) {
  if (!spliced.assets.empty()) {
    OpenAsset(spliced, 0);
    const AssetState state = spliced.assets.front().state;
    if (state != AssetState::kReady && state != AssetState::kFailed) {
      return false;
    }
  }
  if (spliced.stage == SpliceStage::kResolved) {
    spliced.stage = SpliceStage::kActive;
    spliced.ps_us = spliced.start_us + flow.shift_us;
    Notify(SpliceEventType::kBreakStarted, spliced, 0);
  }
  flow.phase = Phase::kBreak;
  flow.asset = 0;
  flow.asset_started = false;
  return true;
}

AssetStep InterstitialSplicer::Impl::PrepareAsset(Flow& flow,
                                                  BreakData& spliced) {
  const Asset& asset = spliced.assets[flow.asset];
  OpenAsset(spliced, flow.asset);
  if (asset.state == AssetState::kFailed) {
    ++flow.asset;
    flow.asset_started = false;
    return AssetStep::kSkip;
  }
  if (asset.state != AssetState::kReady) {
    return AssetStep::kBlocked;
  }
  OpenAsset(spliced, flow.asset + 1);
  return AssetStep::kReady;
}

std::optional<std::uint32_t> InterstitialSplicer::Impl::NativeTrack(
    const Flow& flow, const Asset& asset) {
  for (const auto& [native_id, primary_id] : asset.track_map) {
    if (primary_id == flow.id) {
      return native_id;
    }
  }
  return std::nullopt;
}

Produced InterstitialSplicer::Impl::ProduceBreak(Flow& flow) {
  BreakData& spliced = *breaks_[flow.break_index];
  for (;;) {
    if (flow.asset >= spliced.assets.size()) {
      flow.phase = Phase::kResume;
      if (flow.lead && !spliced.resume_decided) {
        spliced.total_us = TotalOf(spliced);
      }
      return Produced::kAdvanced;
    }
    const AssetStep step = PrepareAsset(flow, spliced);
    if (step == AssetStep::kSkip) {
      continue;
    }
    if (step == AssetStep::kBlocked) {
      return Produced::kBlocked;
    }
    Asset& asset = spliced.assets[flow.asset];
    const std::optional<std::uint32_t> native = NativeTrack(flow, asset);
    if (!native.has_value()) {
      EndAssetForFlow(flow, spliced);
      continue;
    }
    Lane& lane = asset.lanes[*native];
    Replenish(lane, *asset.source, asset.ticket, *native);
    if (lane.queue.empty()) {
      if (!lane.eos) {
        return Produced::kBlocked;
      }
      EndAssetForFlow(flow, spliced);
      continue;
    }
    const Emission emission = EmitAssetSample(flow, spliced, asset, *native);
    if (emission == Emission::kEmitted) {
      return Produced::kSample;
    }
    if (emission == Emission::kBlocked) {
      return Produced::kBlocked;
    }
    EndAssetForFlow(flow, spliced);
  }
}

InterstitialSplicer::Impl::Emission InterstitialSplicer::Impl::EmitAssetSample(
    Flow& flow, BreakData& spliced, Asset& asset, std::uint32_t native) {
  Lane& lane = asset.lanes[native];
  const std::int64_t base = BaseOf(spliced, flow.asset);
  if (!Known(base)) {
    return Emission::kBlocked;
  }
  Entry& front = lane.queue.front();
  const std::int64_t duration = DurationUs(front.sample);
  const std::int64_t output =
      base + (PresentationUs(front.sample) - asset.origin_us);
  const std::int64_t asset_length = AssetDuration(spliced, flow.asset);
  std::int64_t boundary = Known(asset_length) ? base + asset_length : kFarUs;
  if (Known(spliced.limit_us)) {
    boundary = std::min(boundary, spliced.ps_us + spliced.limit_us);
  }
  if (output >= boundary) {
    return Emission::kBoundary;
  }
  Entry entry = std::move(front);
  lane.queue.pop_front();
  penumbra::EncodedSample& sample = entry.sample;
  const std::int64_t shift = base - asset.origin_us;
  sample.track_id = flow.id;
  sample.pts = Shifted(sample.pts, shift);
  sample.dts = Shifted(sample.dts, shift);
  if (flow.type == penumbra::StreamType::kAudio &&
      output + duration > boundary) {
    AddTrim(sample.trim_end, sample.pts, output + duration - boundary);
  }
  std::shared_ptr<const penumbra::StreamInfo> stated = sample.config_change;
  if (stated == nullptr && !flow.asset_started) {
    stated = asset.described[native];
  }
  sample.config_change =
      stated == nullptr ? nullptr : Rewritten(asset, stated, flow.id);
  if (!flow.asset_started) {
    sample.discontinuity = true;
    flow.asset_started = true;
    if (flow.lead) {
      Notify(SpliceEventType::kAssetStarted, spliced, flow.asset);
    }
  }
  asset.emitted_us = std::max(asset.emitted_us, output + duration - base);
  flow.ready.push_back(std::move(entry));
  return Emission::kEmitted;
}

void InterstitialSplicer::Impl::EndAssetForFlow(Flow& flow,
                                                BreakData& spliced) {
  Asset& asset = spliced.assets[flow.asset];
  for (const auto& [native_id, primary_id] : asset.track_map) {
    if (primary_id != flow.id) {
      continue;
    }
    Lane& lane = asset.lanes[native_id];
    if (!Known(asset.duration_us) && Known(lane.last_end_us)) {
      asset.duration_us =
          std::max<std::int64_t>(lane.last_end_us - asset.origin_us, 0);
    }
    lane.queue.clear();
  }
  if (flow.lead && asset.state == AssetState::kReady) {
    Notify(SpliceEventType::kAssetEnded, spliced, flow.asset);
  }
  ++flow.asset;
  flow.asset_started = false;
}

bool InterstitialSplicer::Impl::DecideResume(Flow& flow, BreakData& spliced,
                                             Lane& lane) {
  const std::int64_t target = spliced.start_us + spliced.resume_offset_us;
  while (!lane.queue.empty()) {
    const Entry& front = lane.queue.front();
    const std::int64_t start = PresentationUs(front.sample);
    const bool access_point =
        flow.type != penumbra::StreamType::kVideo || front.sample.key_frame;
    if (Known(start) && start >= target && access_point) {
      spliced.resume_us = start;
      break;
    }
    NoteConfig(flow, front);
    lane.queue.pop_front();
  }
  if (!Known(spliced.resume_us)) {
    if (!lane.eos) {
      return false;
    }
    spliced.resume_us =
        Known(lane.last_end_us) ? std::max(lane.last_end_us, target) : target;
  }
  spliced.resume_decided = true;
  spliced.total_us = TotalOf(spliced);
  return true;
}

void InterstitialSplicer::Impl::DropBeforeResume(Flow& flow,
                                                 const BreakData& spliced,
                                                 Lane& lane) {
  while (!lane.queue.empty()) {
    const Entry& front = lane.queue.front();
    const std::int64_t start = PresentationUs(front.sample);
    const std::int64_t end = start + DurationUs(front.sample);
    if (!Known(start) || end > spliced.resume_us ||
        start >= spliced.resume_us) {
      if (Known(start) && start < spliced.resume_us) {
        flow.trim_start_us = spliced.resume_us - start;
      }
      return;
    }
    NoteConfig(flow, front);
    lane.queue.pop_front();
  }
}

Produced InterstitialSplicer::Impl::ProduceResume(Flow& flow) {
  BreakData& spliced = *breaks_[flow.break_index];
  ReplenishPrimary(flow);
  Lane& lane = primary_lanes_[flow.id];
  if (!spliced.resume_decided &&
      (!flow.lead || !DecideResume(flow, spliced, lane))) {
    return Produced::kBlocked;
  }
  DropBeforeResume(flow, spliced, lane);
  if (lane.queue.empty() && !lane.eos) {
    return Produced::kBlocked;
  }
  LeaveBreak(flow, spliced);
  return Produced::kAdvanced;
}

void InterstitialSplicer::Impl::LeaveBreak(Flow& flow, BreakData& spliced) {
  flow.shift_us += spliced.total_us - (spliced.resume_us - spliced.start_us);
  flow.phase = Phase::kPrimary;
  flow.break_index = IndexOf(spliced) + 1;
  flow.announce_primary = true;
  flow.discontinuity_next = true;
  flow.asset_started = false;
  if (flow.lead) {
    FinishBreak(spliced);
  }
  ReleaseFinished();
}

void InterstitialSplicer::Impl::FinishBreak(BreakData& spliced) {
  spliced.stage = SpliceStage::kDone;
  spliced.actual = true;
  Notify(SpliceEventType::kBreakEnded, spliced, 0);
  UpdateDuration();
  OpenAssets();
}

void InterstitialSplicer::Impl::ReleaseFinished() {
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    BreakData& spliced = *breaks_[index];
    if (spliced.stage != SpliceStage::kDone || spliced.released) {
      continue;
    }
    const bool passed = std::ranges::all_of(flows_, [index](const Flow& flow) {
      return flow.break_index > index || flow.eos_sent;
    });
    if (passed) {
      ReleaseAssets(spliced);
    }
  }
}

void InterstitialSplicer::Impl::ReleaseAssets(BreakData& spliced) {
  for (Asset& asset : spliced.assets) {
    if (asset.source != nullptr) {
      asset.source->Close();
    }
    asset.source.reset();
    asset.sink.reset();
    asset.lanes.clear();
  }
  spliced.released = true;
}

void InterstitialSplicer::Impl::BuildAssets(BreakData& spliced) {
  spliced.assets.clear();
  spliced.assets.reserve(spliced.specs.size());
  for (const SpliceAssetSpec& spec : spliced.specs) {
    Asset asset;
    asset.spec = spec;
    asset.duration_us = spec.declared_duration.is_finite()
                            ? spec.declared_duration.InMicroseconds()
                            : kUnknownUs;
    spliced.assets.push_back(std::move(asset));
  }
  spliced.released = false;
}

void InterstitialSplicer::Impl::OpenAssets() {
  if (!opened_ || closed_) {
    return;
  }
  std::size_t first = breaks_.size();
  for (const Flow& flow : flows_) {
    first = std::min(first, flow.break_index);
  }
  for (std::size_t index = first; index < breaks_.size(); ++index) {
    BreakData& spliced = *breaks_[index];
    if (spliced.stage == SpliceStage::kResolved ||
        spliced.stage == SpliceStage::kActive) {
      OpenAsset(spliced, 0);
      return;
    }
  }
}

void InterstitialSplicer::Impl::ForwardAssetSinkQueries(
    AssetSink::Hooks& hooks) {
  const std::weak_ptr<Impl> weak = weak_from_this();
  hooks.limits =
      [weak](penumbra::SeekTicket ticket) -> std::optional<AdaptationLimits> {
    const std::shared_ptr<Impl> self = weak.lock();
    return self == nullptr || self->upper_ == nullptr
               ? std::nullopt
               : self->upper_->AdaptationLimitsFor(ticket);
  };
  hooks.forward_goal = [weak]() -> std::optional<std::int64_t> {
    const std::shared_ptr<Impl> self = weak.lock();
    return self == nullptr || self->upper_ == nullptr
               ? std::nullopt
               : self->upper_->EffectiveForwardGoalMs();
  };
  hooks.resume_goal = [weak]() -> std::optional<std::int64_t> {
    const std::shared_ptr<Impl> self = weak.lock();
    return self == nullptr || self->upper_ == nullptr
               ? std::nullopt
               : self->upper_->EffectiveResumeGoalMs();
  };
  hooks.byte_budget = [weak](penumbra::StreamType type) {
    const std::shared_ptr<Impl> self = weak.lock();
    return self == nullptr || self->upper_ == nullptr
               ? std::nullopt
               : self->upper_->EffectiveByteBudget(type);
  };
}

void InterstitialSplicer::Impl::OpenAsset(BreakData& spliced,
                                          std::size_t index) {
  if (!opened_ || closed_ || index >= spliced.assets.size() ||
      spliced.released) {
    return;
  }
  Asset& asset = spliced.assets[index];
  if (asset.state != AssetState::kPending) {
    return;
  }
  if (!options_.asset_source) {
    FailAsset(spliced, index, "no asset source is configured");
    return;
  }
  asset.source = options_.asset_source(asset.spec.uri);
  if (asset.source == nullptr) {
    FailAsset(spliced, index, "no source for the asset");
    return;
  }
  asset.state = AssetState::kOpening;
  asset.ticket = ticket_;
  const std::weak_ptr<Impl> weak = weak_from_this();
  BreakData* owner = &spliced;
  const std::uint64_t generation = generation_;
  AssetSink::Hooks hooks;
  hooks.opened = [weak, owner, index,
                  generation](const SourceDescription& value) {
    if (const std::shared_ptr<Impl> self = weak.lock();
        self != nullptr && generation == self->generation_) {
      self->AssetOpened(owner, index, value);
    }
  };
  hooks.open_failed = [weak, owner, index,
                       generation](const base::ErrorDetail& detail) {
    if (const std::shared_ptr<Impl> self = weak.lock();
        self != nullptr && generation == self->generation_) {
      self->FailAsset(*owner, index, Describe(detail));
      self->Pump();
    }
  };
  hooks.samples = [weak, owner, index, generation](
                      penumbra::SeekTicket ticket, std::uint32_t track,
                      std::vector<penumbra::EncodedSample> samples) {
    if (const std::shared_ptr<Impl> self = weak.lock();
        self != nullptr && generation == self->generation_) {
      self->AssetSamples(owner, index, ticket, track, std::move(samples));
    }
  };
  hooks.end = [weak, owner, index, generation](penumbra::SeekTicket ticket,
                                               std::uint32_t track) {
    if (const std::shared_ptr<Impl> self = weak.lock();
        self != nullptr && generation == self->generation_) {
      self->AssetEnd(owner, index, ticket, track);
    }
  };
  hooks.error = [weak, owner, index,
                 generation](const base::ErrorDetail& detail) {
    if (const std::shared_ptr<Impl> self = weak.lock();
        self != nullptr && generation == self->generation_) {
      self->AssetError(*owner, index, detail);
    }
  };
  ForwardAssetSinkQueries(hooks);
  asset.sink = std::make_shared<AssetSink>(std::move(hooks));
  asset.source->SetMediaLoading(media_loading_);
  asset.source->Open(asset.sink);
}

void InterstitialSplicer::Impl::AssetOpened(
    BreakData* spliced, std::size_t index,
    const SourceDescription& description) {
  if (index >= spliced->assets.size()) {
    return;
  }
  Asset& asset = spliced->assets[index];
  if (asset.state != AssetState::kOpening) {
    return;
  }
  SelectAssetLanguage(asset, description);
  MapAssetTracks(asset, description);
  if (asset.track_map.empty()) {
    FailAsset(*spliced, index, "the asset has no audio or video");
    Pump();
    return;
  }
  if (description.duration.is_finite() &&
      description.duration.InMicroseconds() > 0) {
    asset.duration_us = description.duration.InMicroseconds();
  }
  asset.state = AssetState::kLoading;
  std::vector<std::uint32_t> natives;
  for (const auto& entry : asset.track_map) {
    natives.push_back(entry.first);
    asset.lanes[entry.first];
  }
  for (const std::uint32_t native : natives) {
    if (asset.source == nullptr) {
      return;
    }
    Replenish(asset.lanes[native], *asset.source, asset.ticket, native);
  }
  CheckAssetReady(*spliced, index);
  Pump();
}

void InterstitialSplicer::Impl::SelectAssetLanguage(
    Asset& asset, const SourceDescription& description) {
  if (audio_language_.empty() || asset.source == nullptr) {
    return;
  }
  const auto wanted =
      std::ranges::find(description.audio_tracks, audio_language_,
                        &umbra::player::AudioTrack::language);
  if (wanted != description.audio_tracks.end() && !wanted->enabled) {
    static_cast<void>(asset.source->SelectAudioTrack(wanted->id));
  }
}

void InterstitialSplicer::Impl::MapAssetTracks(
    Asset& asset, const SourceDescription& description) {
  for (const penumbra::StreamConfig& stream : description.streams) {
    const penumbra::StreamType type = stream.info.type();
    if (type == penumbra::StreamType::kText) {
      continue;
    }
    const bool taken =
        std::ranges::any_of(asset.track_map, [&](const auto& entry) {
          const Flow* flow = FindFlow(entry.second);
          return flow != nullptr && flow->type == type;
        });
    if (taken) {
      continue;
    }
    const auto flow = std::ranges::find(flows_, type, &Flow::type);
    if (flow == flows_.end()) {
      continue;
    }
    asset.track_map[stream.info.track_id] = flow->id;
    asset.described[stream.info.track_id] =
        std::make_shared<const penumbra::StreamInfo>(stream.info);
  }
}

std::shared_ptr<const penumbra::StreamInfo>
InterstitialSplicer::Impl::Rewritten(
    Asset& asset, const std::shared_ptr<const penumbra::StreamInfo>& original,
    std::uint32_t primary_id) {
  for (const Rewrite& rewrite : asset.rewrites) {
    if (rewrite.original == original) {
      return rewrite.rewritten;
    }
  }
  penumbra::StreamInfo copy = *original;
  copy.track_id = primary_id;
  auto rewritten =
      std::make_shared<const penumbra::StreamInfo>(std::move(copy));
  asset.rewrites.push_back({.original = original, .rewritten = rewritten});
  return rewritten;
}

void InterstitialSplicer::Impl::AssetSamples(
    BreakData* spliced, std::size_t index, penumbra::SeekTicket ticket,
    std::uint32_t track_id, std::vector<penumbra::EncodedSample> samples) {
  if (index >= spliced->assets.size()) {
    return;
  }
  Asset& asset = spliced->assets[index];
  if ((asset.state != AssetState::kLoading &&
       asset.state != AssetState::kReady) ||
      ticket != asset.ticket) {
    return;
  }
  const auto lane_it = asset.lanes.find(track_id);
  if (lane_it == asset.lanes.end()) {
    return;
  }
  Lane& lane = lane_it->second;
  lane.outstanding -= std::min(lane.outstanding, samples.size());
  lane.seen = true;
  for (penumbra::EncodedSample& sample : samples) {
    const std::int64_t start = PresentationUs(sample);
    if (Known(start)) {
      if (!Known(lane.first_us)) {
        lane.first_us = start;
      }
      lane.last_end_us = std::max(lane.last_end_us, start + DurationUs(sample));
    }
    Entry entry;
    entry.sample = std::move(sample);
    lane.queue.push_back(std::move(entry));
  }
  CheckAssetReady(*spliced, index);
  Pump();
}

void InterstitialSplicer::Impl::AssetError(BreakData& spliced,
                                           std::size_t index,
                                           const base::ErrorDetail& detail) {
  if (detail.severity != base::ErrorSeverity::kDegraded) {
    FailAsset(spliced, index, Describe(detail));
    Pump();
  } else if (upper_ != nullptr) {
    upper_->OnSourceError(detail);
  }
}

void InterstitialSplicer::Impl::AssetEnd(BreakData* spliced, std::size_t index,
                                         penumbra::SeekTicket ticket,
                                         std::uint32_t track_id) {
  if (index >= spliced->assets.size()) {
    return;
  }
  Asset& asset = spliced->assets[index];
  if ((asset.state != AssetState::kLoading &&
       asset.state != AssetState::kReady) ||
      ticket != asset.ticket) {
    return;
  }
  const auto lane_it = asset.lanes.find(track_id);
  if (lane_it == asset.lanes.end()) {
    return;
  }
  lane_it->second.eos = true;
  lane_it->second.outstanding = 0;
  lane_it->second.seen = true;
  CheckAssetReady(*spliced, index);
  Pump();
}

void InterstitialSplicer::Impl::CheckAssetReady(BreakData& spliced,
                                                std::size_t index) {
  Asset& asset = spliced.assets[index];
  if (asset.state != AssetState::kLoading) {
    return;
  }
  std::int64_t origin = kUnknownUs;
  bool any_media = false;
  for (const auto& [native, lane] : asset.lanes) {
    if (!lane.seen) {
      return;
    }
    if (Known(lane.first_us)) {
      any_media = true;
      origin = Known(origin) ? std::min(origin, lane.first_us) : lane.first_us;
    }
  }
  if (!any_media) {
    FailAsset(spliced, index, "the asset holds no media");
    return;
  }
  asset.origin_us = origin;
  asset.state = AssetState::kReady;
}

void InterstitialSplicer::Impl::FailAsset(BreakData& spliced, std::size_t index,
                                          std::string message) {
  if (index >= spliced.assets.size()) {
    return;
  }
  Asset& asset = spliced.assets[index];
  if (asset.state == AssetState::kFailed) {
    return;
  }
  const bool played = asset.state == AssetState::kReady;
  asset.state = AssetState::kFailed;
  asset.duration_us = played ? asset.emitted_us : 0;
  if (asset.source != nullptr) {
    asset.source->Close();
  }
  asset.source.reset();
  asset.sink.reset();
  asset.lanes.clear();
  Notify(SpliceEventType::kAssetFailed, spliced, index, std::move(message));
}

std::int64_t InterstitialSplicer::Impl::AssetDuration(const BreakData& spliced,
                                                      std::size_t index) {
  return spliced.assets[index].duration_us;
}

std::int64_t InterstitialSplicer::Impl::BaseOf(const BreakData& spliced,
                                               std::size_t index) {
  std::int64_t base = spliced.ps_us;
  for (std::size_t earlier = 0; earlier < index; ++earlier) {
    const std::int64_t length = AssetDuration(spliced, earlier);
    if (!Known(length)) {
      return kUnknownUs;
    }
    base += length;
  }
  return base;
}

std::int64_t InterstitialSplicer::Impl::TotalOf(const BreakData& spliced) {
  std::int64_t total = 0;
  for (std::size_t index = 0; index < spliced.assets.size(); ++index) {
    const std::int64_t length = AssetDuration(spliced, index);
    total += Known(length) ? length : 0;
  }
  if (Known(spliced.limit_us)) {
    total = std::min(total, spliced.limit_us);
  }
  return total;
}

std::int64_t InterstitialSplicer::Impl::PredictedTotal(
    const BreakData& spliced) {
  return TotalOf(spliced);
}

std::int64_t InterstitialSplicer::Impl::ShiftAfter(const BreakData& spliced) {
  if (spliced.actual) {
    return spliced.total_us - (spliced.resume_us - spliced.start_us);
  }
  return PredictedTotal(spliced) - spliced.resume_offset_us;
}

bool InterstitialSplicer::Impl::Occupies(const BreakData& spliced) {
  return spliced.stage == SpliceStage::kResolved ||
         spliced.stage == SpliceStage::kActive ||
         spliced.stage == SpliceStage::kDone;
}

std::int64_t InterstitialSplicer::Impl::StartOf(const BreakData& spliced,
                                                std::int64_t shift_us) {
  return spliced.actual ||
                 (spliced.stage == SpliceStage::kActive && Known(spliced.ps_us))
             ? spliced.ps_us
             : spliced.start_us + shift_us;
}

InterstitialSplicer::Impl::Located InterstitialSplicer::Impl::Locate(
    std::int64_t time_us) const {
  std::int64_t shift = 0;
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    const BreakData& spliced = *breaks_[index];
    if (!Occupies(spliced)) {
      continue;
    }
    const std::int64_t start = StartOf(spliced, shift);
    const std::int64_t total =
        spliced.actual ? spliced.total_us : PredictedTotal(spliced);
    if (time_us < start) {
      return {.in_break = false, .index = index, .shift_us = shift, .ps_us = 0};
    }
    if (time_us < start + total) {
      return {
          .in_break = true, .index = index, .shift_us = shift, .ps_us = start};
    }
    shift += ShiftAfter(spliced);
  }
  return {.in_break = false,
          .index = breaks_.size(),
          .shift_us = shift,
          .ps_us = 0};
}

std::int64_t InterstitialSplicer::Impl::ShiftBefore(std::size_t index) const {
  std::int64_t shift = 0;
  for (std::size_t earlier = 0; earlier < index && earlier < breaks_.size();
       ++earlier) {
    if (Occupies(*breaks_[earlier])) {
      shift += ShiftAfter(*breaks_[earlier]);
    }
  }
  return shift;
}

std::int64_t InterstitialSplicer::Impl::ResumeClamp(
    std::int64_t primary_us, std::int64_t time_us) const {
  const Located located = Locate(time_us);
  std::int64_t floor = primary_us;
  for (std::size_t index = 0; index < located.index && index < breaks_.size();
       ++index) {
    const BreakData& spliced = *breaks_[index];
    if (!Occupies(spliced)) {
      continue;
    }
    const std::int64_t resume =
        spliced.actual ? spliced.resume_us
                       : spliced.start_us + spliced.resume_offset_us;
    floor = std::max(floor, resume);
  }
  return floor;
}

SeekPoint InterstitialSplicer::Impl::ResolveSeek(penumbra::MediaTime position,
                                                 SeekMode mode,
                                                 FastSeekSnap snap) const {
  if (!position.is_finite() || breaks_.empty()) {
    last_resolved_ = Resolved{};
    return primary_source_->ResolveSeek(position, mode, snap);
  }
  const Located located = Locate(position.InMicroseconds());
  if (located.in_break) {
    last_resolved_ = {.decode_us = located.ps_us,
                      .presentation_us = located.ps_us,
                      .shift_us = located.shift_us,
                      .replay = true,
                      .index = located.index};
    const penumbra::MediaTime start =
        penumbra::MediaTime::FromMicroseconds(located.ps_us);
    return {.presentation_time = start, .decode_time = start};
  }
  const std::int64_t primary_us = position.InMicroseconds() - located.shift_us;
  SeekPoint point = primary_source_->ResolveSeek(
      penumbra::MediaTime::FromMicroseconds(primary_us), mode, snap);
  if (point.presentation_time.is_finite()) {
    const std::int64_t clamped = ResumeClamp(
        point.presentation_time.InMicroseconds(), position.InMicroseconds());
    point.presentation_time = penumbra::MediaTime::FromMicroseconds(clamped);
    if (point.decode_time.is_finite() &&
        point.decode_time > point.presentation_time) {
      point.decode_time = point.presentation_time;
    }
  }
  if (point.presentation_time.is_finite() && point.decode_time.is_finite()) {
    last_resolved_ = {
        .decode_us = point.decode_time.InMicroseconds() + located.shift_us,
        .presentation_us =
            point.presentation_time.InMicroseconds() + located.shift_us,
        .shift_us = located.shift_us,
        .replay = false,
        .index = located.index};
    point.presentation_time =
        penumbra::MediaTime::FromMicroseconds(last_resolved_.presentation_us);
    point.decode_time =
        penumbra::MediaTime::FromMicroseconds(last_resolved_.decode_us);
  }
  return point;
}

bool InterstitialSplicer::Impl::ResolveSeekByScanning(
    penumbra::MediaTime position, FastSeekSnap snap,
    std::function<void(SeekPoint)> resolved) {
  if (!position.is_finite()) {
    return primary_source_->ResolveSeekByScanning(position, snap,
                                                  std::move(resolved));
  }
  const Located located = Locate(position.InMicroseconds());
  if (located.in_break) {
    return false;
  }
  const std::int64_t shift = located.shift_us;
  const std::int64_t request = position.InMicroseconds();
  const std::weak_ptr<Impl> weak = weak_from_this();
  return primary_source_->ResolveSeekByScanning(
      penumbra::MediaTime::FromMicroseconds(request - shift), snap,
      [weak, shift, done = std::move(resolved)](SeekPoint point) {
        if (point.presentation_time.is_finite()) {
          point.presentation_time =
              point.presentation_time +
              penumbra::TimeDelta::FromMicroseconds(shift);
        }
        if (point.decode_time.is_finite()) {
          point.decode_time =
              point.decode_time + penumbra::TimeDelta::FromMicroseconds(shift);
        }
        if (const std::shared_ptr<Impl> self = weak.lock();
            self != nullptr && point.presentation_time.is_finite() &&
            point.decode_time.is_finite()) {
          self->last_resolved_ = {
              .decode_us = point.decode_time.InMicroseconds(),
              .presentation_us = point.presentation_time.InMicroseconds(),
              .shift_us = shift,
              .replay = false,
              .index = 0};
        }
        done(point);
      });
}

void InterstitialSplicer::Impl::ResetBreakForSeek(BreakData& spliced) {
  if (!spliced.released) {
    ReleaseAssets(spliced);
  }
  spliced.stage = SpliceStage::kResolved;
  spliced.actual = false;
  spliced.ps_us = kUnknownUs;
  spliced.total_us = kUnknownUs;
  spliced.resume_us = kUnknownUs;
  spliced.resume_decided = false;
  BuildAssets(spliced);
}

void InterstitialSplicer::Impl::SkipPlayedBreak(BreakData& spliced,
                                                std::size_t index) {
  if (spliced.stage == SpliceStage::kExpected) {
    spliced.stage = SpliceStage::kCancelled;
    return;
  }
  if (!Occupies(spliced) || spliced.actual) {
    return;
  }
  spliced.total_us = PredictedTotal(spliced);
  spliced.ps_us = spliced.start_us + ShiftBefore(index);
  spliced.resume_us = spliced.start_us + spliced.resume_offset_us;
  spliced.resume_decided = true;
  spliced.actual = true;
  spliced.stage = SpliceStage::kDone;
  if (!spliced.released) {
    ReleaseAssets(spliced);
  }
}

std::size_t InterstitialSplicer::Impl::ClassifyBreaks(const Resolved& target) {
  const std::int64_t primary_target = target.presentation_us - target.shift_us;
  std::size_t first_ahead = breaks_.size();
  for (std::size_t index = 0; index < breaks_.size(); ++index) {
    BreakData& spliced = *breaks_[index];
    const bool behind = target.replay ? index < target.index
                                      : spliced.start_us < primary_target;
    if (behind) {
      SkipPlayedBreak(spliced, index);
      continue;
    }
    first_ahead = std::min(first_ahead, index);
    if (Occupies(spliced)) {
      ResetBreakForSeek(spliced);
    }
  }
  return first_ahead;
}

void InterstitialSplicer::Impl::ResetFlows(std::size_t first_ahead,
                                           std::int64_t shift_us) {
  for (Flow& flow : flows_) {
    flow.ready.clear();
    flow.requested = 0;
    flow.eos_sent = false;
    flow.phase = Phase::kPrimary;
    flow.break_index = first_ahead;
    flow.asset = 0;
    flow.shift_us = shift_us;
    flow.passed_us = kUnknownUs;
    flow.trim_start_us = 0;
    flow.announce_primary = true;
    flow.discontinuity_next = false;
    flow.asset_started = false;
  }
}

InterstitialSplicer::Impl::Resolved InterstitialSplicer::Impl::SeekTarget(
    penumbra::MediaTime decode_position) const {
  const std::int64_t decode_us = decode_position.InMicroseconds();
  if (decode_position.is_finite() && last_resolved_.decode_us == decode_us) {
    return last_resolved_;
  }
  const Located located = Locate(decode_us);
  Resolved target;
  target.decode_us = located.in_break ? located.ps_us : decode_us;
  target.presentation_us = target.decode_us;
  target.shift_us = located.shift_us;
  target.replay = located.in_break;
  target.index = located.index;
  return target;
}

void InterstitialSplicer::Impl::Seek(penumbra::SeekTicket ticket,
                                     penumbra::MediaTime decode_position) {
  if (closed_) {
    return;
  }
  const Resolved target = SeekTarget(decode_position);
  last_resolved_ = Resolved{};
  ++generation_;
  ticket_ = ticket;
  ResetLanes();
  const std::size_t first_ahead = ClassifyBreaks(target);
  const std::int64_t shift = ShiftBefore(first_ahead);
  ResetFlows(first_ahead, shift);
  penumbra::MediaTime primary_decode = penumbra::MediaTime::FromMicroseconds(
      decode_position.InMicroseconds() - target.shift_us);
  if (target.replay && target.index < breaks_.size()) {
    BreakData& spliced = *breaks_[target.index];
    spliced.stage = SpliceStage::kActive;
    spliced.ps_us = spliced.start_us + shift;
    for (Flow& flow : flows_) {
      flow.phase = Phase::kBreak;
    }
    primary_decode =
        primary_source_
            ->ResolveSeek(penumbra::MediaTime::FromMicroseconds(
                              spliced.start_us + spliced.resume_offset_us),
                          SeekMode::kAccurate, FastSeekSnap::kPrevious)
            .decode_time;
  }
  primary_source_->Seek(ticket, primary_decode);
  OpenAssets();
  UpdateDuration();
}

absl::Status InterstitialSplicer::Impl::Expect(SpliceBreak spliced) {
  if (closed_) {
    return absl::FailedPreconditionError("the splicer is closed");
  }
  if (spliced.id.empty() || !spliced.start.is_finite() ||
      spliced.start.InMicroseconds() < 0 ||
      !spliced.resume_offset.is_finite() ||
      spliced.resume_offset.InMicroseconds() < 0 ||
      (!spliced.playout_limit.is_unknown() &&
       (!spliced.playout_limit.is_finite() ||
        spliced.playout_limit.InMicroseconds() < 0))) {
    return absl::InvalidArgumentError("the break is not valid");
  }
  for (const auto& existing : breaks_) {
    if (existing->spec.id == spliced.id) {
      return absl::AlreadyExistsError("the break is already expected");
    }
  }
  const std::int64_t start = spliced.start.InMicroseconds();
  if (!breaks_.empty()) {
    const BreakData& previous = *breaks_.back();
    if (start < previous.start_us + previous.resume_offset_us) {
      return absl::InvalidArgumentError(
          "the break starts before the previous break resumes");
    }
  }
  for (const Flow& flow : flows_) {
    if (flow.phase != Phase::kPrimary ||
        (Known(flow.passed_us) && flow.passed_us >= start)) {
      return absl::FailedPreconditionError("the primary has passed the break");
    }
  }
  auto data = std::make_unique<BreakData>();
  data->start_us = start;
  data->resume_offset_us = spliced.resume_offset.InMicroseconds();
  data->limit_us = spliced.playout_limit.is_finite()
                       ? spliced.playout_limit.InMicroseconds()
                       : kUnknownUs;
  data->spec = std::move(spliced);
  breaks_.push_back(std::move(data));
  return absl::OkStatus();
}

absl::Status InterstitialSplicer::Impl::Resolve(
    std::string_view id, std::vector<SpliceAssetSpec> assets) {
  const auto found = std::ranges::find_if(
      breaks_, [id](const auto& item) { return item->spec.id == id; });
  if (found == breaks_.end()) {
    return absl::NotFoundError("the break is not expected");
  }
  BreakData& spliced = **found;
  if (spliced.stage != SpliceStage::kExpected) {
    return absl::FailedPreconditionError("the break is not waiting for assets");
  }
  if (assets.empty() ||
      std::ranges::any_of(assets, [](const SpliceAssetSpec& asset) {
        return asset.uri.empty();
      })) {
    return absl::InvalidArgumentError("the break needs assets with a URI");
  }
  spliced.specs = std::move(assets);
  BuildAssets(spliced);
  spliced.stage = SpliceStage::kResolved;
  OpenAssets();
  UpdateDuration();
  Pump();
  return absl::OkStatus();
}

absl::Status InterstitialSplicer::Impl::Cancel(std::string_view id) {
  const auto found = std::ranges::find_if(
      breaks_, [id](const auto& item) { return item->spec.id == id; });
  if (found == breaks_.end()) {
    return absl::NotFoundError("the break is not expected");
  }
  BreakData& spliced = **found;
  if (spliced.stage != SpliceStage::kExpected &&
      spliced.stage != SpliceStage::kResolved) {
    return absl::FailedPreconditionError("the break has started");
  }
  if (!spliced.released) {
    ReleaseAssets(spliced);
  }
  spliced.stage = SpliceStage::kCancelled;
  UpdateDuration();
  Pump();
  return absl::OkStatus();
}

void InterstitialSplicer::Impl::SetLanguages(std::string audio,
                                             std::string text) {
  audio_language_ = std::move(audio);
  text_language_ = std::move(text);
}

std::vector<SpliceBreakState> InterstitialSplicer::Impl::Breaks() const {
  std::vector<SpliceBreakState> states;
  std::int64_t shift = 0;
  for (const auto& item : breaks_) {
    const BreakData& spliced = *item;
    SpliceBreakState state;
    state.id = spliced.spec.id;
    state.stage = spliced.stage;
    if (Occupies(spliced)) {
      const std::int64_t start = StartOf(spliced, shift);
      const std::int64_t total =
          spliced.actual ? spliced.total_us : PredictedTotal(spliced);
      state.presentation_start = penumbra::MediaTime::FromMicroseconds(start);
      state.presentation_end =
          penumbra::MediaTime::FromMicroseconds(start + total);
      if (spliced.actual) {
        state.primary_resume =
            penumbra::MediaTime::FromMicroseconds(spliced.resume_us);
      }
      shift += ShiftAfter(spliced);
    }
    states.push_back(std::move(state));
  }
  return states;
}

void InterstitialSplicer::Impl::Notify(SpliceEventType type,
                                       const BreakData& spliced,
                                       std::size_t asset_index,
                                       std::string message) const {
  if (!options_.observer) {
    return;
  }
  SpliceEvent event;
  event.type = type;
  event.break_id = spliced.spec.id;
  event.asset_index = asset_index;
  event.message = std::move(message);
  if (asset_index < spliced.assets.size()) {
    event.uri = spliced.assets[asset_index].spec.uri;
  }
  switch (type) {
    case SpliceEventType::kBreakStarted:
      event.presentation_start =
          penumbra::MediaTime::FromMicroseconds(spliced.ps_us);
      break;
    case SpliceEventType::kAssetStarted:
      event.presentation_start =
          penumbra::MediaTime::FromMicroseconds(BaseOf(spliced, asset_index));
      break;
    case SpliceEventType::kAssetEnded: {
      const std::int64_t base = BaseOf(spliced, asset_index);
      const std::int64_t length = AssetDuration(spliced, asset_index);
      event.presentation_start = penumbra::MediaTime::FromMicroseconds(base);
      if (Known(length)) {
        event.presentation_end =
            penumbra::MediaTime::FromMicroseconds(base + length);
      }
      break;
    }
    case SpliceEventType::kBreakEnded:
      event.presentation_start =
          penumbra::MediaTime::FromMicroseconds(spliced.ps_us);
      event.presentation_end = penumbra::MediaTime::FromMicroseconds(
          spliced.ps_us + spliced.total_us);
      event.primary_resume =
          penumbra::MediaTime::FromMicroseconds(spliced.resume_us);
      break;
    case SpliceEventType::kAssetFailed:
      break;
  }
  options_.observer(event);
}

bool InterstitialSplicer::Impl::RestartTrack(penumbra::SeekTicket ticket,
                                             std::uint32_t track_id,
                                             const TrackRestart& window) {
  if (closed_ || !window.earliest.is_finite() || !window.latest.is_finite()) {
    return false;
  }
  for (const auto& item : breaks_) {
    if (item->stage == SpliceStage::kResolved ||
        item->stage == SpliceStage::kActive) {
      return false;
    }
  }
  const Located first = Locate(window.earliest.InMicroseconds());
  const Located last = Locate(window.latest.InMicroseconds());
  if (first.in_break || last.in_break || first.shift_us != last.shift_us) {
    return false;
  }
  Flow* flow = FindFlow(track_id);
  Lane* lane = PrimaryLane(track_id);
  if (flow == nullptr || lane == nullptr || flow->phase != Phase::kPrimary) {
    return false;
  }
  const TrackRestart shifted{
      .earliest = window.earliest -
                  penumbra::TimeDelta::FromMicroseconds(first.shift_us),
      .latest = window.latest -
                penumbra::TimeDelta::FromMicroseconds(first.shift_us)};
  if (!primary_source_->RestartTrack(ticket, track_id, shifted)) {
    return false;
  }
  *lane = Lane{};
  flow->ready.clear();
  flow->announce_primary = true;
  return true;
}

std::optional<absl::Time> InterstitialSplicer::Impl::DateAt(
    penumbra::MediaTime position) const {
  if (!position.is_finite()) {
    return primary_source_->DateAt(position);
  }
  const Located located = Locate(position.InMicroseconds());
  if (located.in_break) {
    return std::nullopt;
  }
  return primary_source_->DateAt(penumbra::MediaTime::FromMicroseconds(
      position.InMicroseconds() - located.shift_us));
}

void InterstitialSplicer::Impl::SetMediaLoading(bool enabled) {
  if (closed_) {
    return;
  }
  media_loading_ = enabled;
  primary_source_->SetMediaLoading(enabled);
  for (const auto& item : breaks_) {
    for (const Asset& asset : item->assets) {
      if (asset.source != nullptr) {
        asset.source->SetMediaLoading(enabled);
      }
    }
  }
}

void InterstitialSplicer::Impl::Close() {
  if (closed_) {
    return;
  }
  closed_ = true;
  ++generation_;
  for (const auto& item : breaks_) {
    if (!item->released) {
      ReleaseAssets(*item);
    }
  }
  primary_source_->Close();
}

InterstitialSplicer::InterstitialSplicer(std::unique_ptr<SampleSource> primary,
                                         SpliceOptions options)
    : impl_(std::make_shared<Impl>(std::move(primary), std::move(options))) {}

InterstitialSplicer::~InterstitialSplicer() { impl_->Close(); }

absl::Status InterstitialSplicer::Expect(SpliceBreak spliced) {
  return impl_->Expect(std::move(spliced));
}

absl::Status InterstitialSplicer::Resolve(std::string_view id,
                                          std::vector<SpliceAssetSpec> assets) {
  return impl_->Resolve(id, std::move(assets));
}

absl::Status InterstitialSplicer::Cancel(std::string_view id) {
  return impl_->Cancel(id);
}

void InterstitialSplicer::SetLanguages(std::string audio, std::string text) {
  impl_->SetLanguages(std::move(audio), std::move(text));
}

std::vector<SpliceBreakState> InterstitialSplicer::Breaks() const {
  return impl_->Breaks();
}

void InterstitialSplicer::Open(std::shared_ptr<SampleSink> sink) {
  impl_->Open(std::move(sink));
}

void InterstitialSplicer::RequestSamples(penumbra::SeekTicket ticket,
                                         uint32_t track_id,
                                         size_t max_samples) {
  impl_->RequestSamples(ticket, track_id, max_samples);
}

SeekPoint InterstitialSplicer::ResolveSeek(penumbra::MediaTime position,
                                           SeekMode mode,
                                           FastSeekSnap snap) const {
  return impl_->ResolveSeek(position, mode, snap);
}

bool InterstitialSplicer::ScansForAccessPoints() const {
  return impl_->Primary().ScansForAccessPoints();
}

bool InterstitialSplicer::ResolveSeekByScanning(
    penumbra::MediaTime position, FastSeekSnap snap,
    std::function<void(SeekPoint)> resolved) {
  return impl_->ResolveSeekByScanning(position, snap, std::move(resolved));
}

void InterstitialSplicer::Seek(penumbra::SeekTicket ticket,
                               penumbra::MediaTime decode_position) {
  impl_->Seek(ticket, decode_position);
}

bool InterstitialSplicer::SelectAudioTrack(std::string_view id) {
  return impl_->Primary().SelectAudioTrack(id);
}

bool InterstitialSplicer::SelectVideoTrack(std::string_view id) {
  return impl_->Primary().SelectVideoTrack(id);
}

bool InterstitialSplicer::ClearVideoTrackSelection() {
  return impl_->Primary().ClearVideoTrackSelection();
}

size_t InterstitialSplicer::QueuedVideoContinuation() const {
  return impl_->Primary().QueuedVideoContinuation();
}

std::shared_ptr<SampleLedger> InterstitialSplicer::Ledger() const {
  return impl_->Primary().Ledger();
}

bool InterstitialSplicer::RestartTrack(penumbra::SeekTicket ticket,
                                       uint32_t track_id,
                                       const TrackRestart& window) {
  return impl_->RestartTrack(ticket, track_id, window);
}

VideoReplacement InterstitialSplicer::VideoReplacementBelow(int32_t height) {
  return impl_->Primary().VideoReplacementBelow(height);
}

void InterstitialSplicer::OnOutputConditionsChanged() {
  impl_->Primary().OnOutputConditionsChanged();
}

std::string InterstitialSplicer::SelectedAudioTrackId() const {
  return impl_->Primary().SelectedAudioTrackId();
}

std::string InterstitialSplicer::SelectedVideoTrackId() const {
  return impl_->Primary().SelectedVideoTrackId();
}

std::optional<penumbra::TransportStatistics>
InterstitialSplicer::GetTransportStatistics() const {
  return impl_->Primary().GetTransportStatistics();
}

std::optional<absl::Time> InterstitialSplicer::DateAt(
    penumbra::MediaTime position) const {
  return impl_->DateAt(position);
}

std::optional<absl::Time> InterstitialSplicer::TimelineStartDate() const {
  return impl_->Primary().TimelineStartDate();
}

void InterstitialSplicer::SetMediaLoading(bool enabled) {
  const auto impl = impl_;
  impl->SetMediaLoading(enabled);
}

void InterstitialSplicer::Close() { impl_->Close(); }

}
