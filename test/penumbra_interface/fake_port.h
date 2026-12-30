#ifndef TEST_PENUMBRA_INTERFACE_FAKE_PORT_H_
#define TEST_PENUMBRA_INTERFACE_FAKE_PORT_H_

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/functional/any_invocable.h"
#include "absl/time/time.h"
#include "fake_network.h"
#include "fake_url_player.h"
#include "penumbra/interface/callback_dispatcher.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/evidence.h"
#include "penumbra/interface/port.h"
#include "penumbra_conformance/control_runner_adapter.h"
#include "umbra/base/sequence_checker.h"
#include "umbra/base/task_runner.h"

namespace penumbra::test {

using RunnerAdapter = conformance::ControlRunnerAdapter;

struct FakeFaults {
  bool deliver_outside_callback_scope = false;
  bool ignore_seek_ticket = false;
  bool regress_media_time = false;
  bool retain_decoder_grant_on_flush = false;
  bool shift_decoder_audio_timestamps = false;
  bool leak_stale_output_after_flush = false;
  bool transport_callback_after_stop = false;
  bool transport_arrival_regresses = false;
  bool fallback_retains_recipients = false;
  bool elementary_samples_before_streams = false;
  bool elementary_duplicate_error = false;
  bool elementary_ignore_pause = false;
  bool ready_before_preroll = false;
  bool presenting_without_ready = false;
  bool end_before_last_output = false;
  bool truncation_keeps_grant = false;
  bool truncation_reports_state = false;
  bool truncation_discards_other_track = false;
  bool half_known_display = false;
  bool evidence_no_attach = false;
  bool evidence_frame_twice = false;
  bool evidence_audio_gap = false;
  bool evidence_silence_while_held = false;
  bool evidence_clock_unrecorded = false;
  bool evidence_state_unrecorded = false;
  bool evidence_stale_ticket = false;
  bool evidence_take_unrecorded = false;
  bool evidence_refusal_unpaired = false;
  bool url_ready_before_description = false;
  bool url_presents_after_end = false;
  bool url_stale_ticket_after_seek = false;
  bool url_selects_without_feature = false;
  bool url_lists_break_only_at_start = false;
};

class FakePlayer;

struct InstanceBudget {
  size_t active = 0;
  size_t created = 0;
  FakePlayer* latest = nullptr;
  std::vector<absl::Status> create_failures;
  std::vector<absl::Status> first_seek_failures;
  absl::AnyInvocable<void() noexcept> on_player_destroyed;
};

class FakePlayer final : public Player {
 public:
  FakePlayer(PlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks,
             std::shared_ptr<InstanceBudget> budget, FakeFaults faults = {},
             bool modelled = false);
  FakePlayer(const FakePlayer&) = delete;
  FakePlayer& operator=(const FakePlayer&) = delete;
  ~FakePlayer() override;
  absl::Status WriteSamples(SeekTicket ticket, uint32_t track_id,
                            std::span<const EncodedSample> samples) override;
  absl::Status WriteFragment(SeekTicket ticket, uint32_t requested_track,
                             const MediaFragment& fragment) override;
  absl::Status EndOfStream(SeekTicket ticket, uint32_t track_id) override;
  absl::Status Seek(SeekTicket ticket, MediaTime position) override;
  absl::Status Flush(SeekTicket ticket) override;
  absl::Status TruncateTrack(SeekTicket ticket, uint32_t track_id,
                             MediaTime from) override;
  absl::Status SetTimeline(const Timeline& timeline) override;
  absl::Status SetDisplaySettings(const DisplaySettings& display) override;
  absl::Status SetAudioSessionSettings(
      const AudioSessionSettings& settings) override;
  absl::Status RequestPlayback(PlaybackRequest request);
  absl::Status SetPlaybackRate(double rate) override;
  absl::Status SetPreservesPitch(bool preserves_pitch) override;
  absl::Status SetVolume(double volume) override;
  absl::Status SetBounds(uint32_t track_id, OutputBounds bounds) override;
  [[nodiscard]] absl::StatusOr<PlaybackSnapshot> GetSnapshot() const override;
  [[nodiscard]] absl::StatusOr<std::optional<DecodedVideoFrame>>
  GetCurrentFrame(uint32_t track_id) const override;
  absl::Status Stop() override;
  [[nodiscard]] const PlayerConfig& Config() const { return config_; }
  absl::Status RequestData(uint32_t track_id, size_t max_samples);
  absl::Status EmitStreaming(bool streaming);
  absl::Status ReportError(PortError error);
  absl::Status Advance(absl::Duration elapsed);
  std::optional<MediaTime> TakeFrame(MediaTime time, bool refuse);
  absl::Status EmitState(PlayerState state,
                         std::optional<uint32_t> track_id = std::nullopt);
  void SetMediaTime(MediaTime time) { snapshot_.media_time = time; }
  void SetDroppedFrames(uint64_t count) { snapshot_.frames.dropped = count; }
  void SetAudioUnderruns(std::optional<uint64_t> count) {
    snapshot_.audio_underruns = count;
  }
  void SetOutputConditions(OutputConditions conditions) {
    snapshot_.output = conditions;
  }
  void FailNextSeek(const absl::Status& status) {
    seek_failures_.push_back(status);
  }
  void FailNextRate(const absl::Status& status) {
    rate_failures_.push_back(status);
  }
  void FailNextTruncation(const absl::Status& status) {
    truncation_failures_.push_back(status);
  }
  void FailNextStops(size_t count) { stop_failures_ = count; }
  void FailNextTimeline(const absl::Status& status) {
    timeline_failures_.push_back(status);
  }
  const std::vector<Timeline>& Timelines() const { return timelines_; }
  const std::vector<DisplaySettings>& DisplayUpdates() const {
    return display_updates_;
  }
  const std::vector<AudioSessionSettings>& AudioSessionUpdates() const {
    return audio_session_updates_;
  }
  struct Truncation {
    uint32_t track_id = 0;
    MediaTime from;
  };
  void SetTruncationGuard(std::optional<TimeDelta> guard) {
    truncation_guard_ = guard;
  }
  void SetDeferredEndReports(bool deferred) {
    deferred_end_reports_ = deferred;
  }
  void SetRejectsCodecChange(bool rejects) { rejects_codec_change_ = rejects; }
  const std::vector<Truncation>& Truncations() const { return truncations_; }
  bool InputEnded(uint32_t track_id) const {
    const auto found = ended_.find(track_id);
    return found != ended_.end() && found->second;
  }
  SeekTicket Ticket() const { return ticket_; }
  bool IsStopped() const { return stopped_; }
  bool PreservesPitch() const { return preserves_pitch_; }
  const DecoderSettings& GetDecoderSettings() const { return config_.decoder; }
  const SyncSettings& GetSyncSettings() const { return config_.sync; }
  const std::vector<double>& Rates() const { return rates_; }
  const std::vector<double>& Volumes() const { return volumes_; }
  const std::vector<MediaTime>& Seeks() const { return seeks_; }
  size_t StopCalls() const { return stop_calls_; }
  size_t FlushCalls() const { return flush_calls_; }
  const std::vector<EncodedSample>& Samples() const { return samples_; }
  std::vector<EncodedSample> TakeSamples() {
    return std::exchange(samples_, {});
  }
  void DiscardSamplesBefore(MediaTime cutoff);
  const std::vector<MediaFragment>& Fragments() const { return fragments_; }

 private:
  enum class ModelPhase { kPrerolling, kReady, kPresenting, kEnded };
  struct ModelStream {
    uint32_t track_id = 0;
    bool audio = false;
    std::vector<MediaTime> ends;
    bool input_ended = false;
    bool reported = false;
  };
  absl::Status CheckRunning() const;
  absl::Status AdvanceTicket(SeekTicket ticket);
  absl::Status ConsumeGrant(uint32_t track_id, size_t count);
  const StreamConfig* FindStream(uint32_t track_id) const;
  void ModelReset();
  void ModelAdd(uint32_t track_id, std::span<const EncodedSample> samples);
  ModelStream* ModelFind(uint32_t track_id);
  [[nodiscard]] int64_t ModelBuffered(const ModelStream& stream) const;
  [[nodiscard]] size_t ModelUnits(const ModelStream& stream) const;
  [[nodiscard]] bool ModelExhausted(const ModelStream& stream) const;
  [[nodiscard]] bool ModelFinished(const ModelStream& stream) const;
  [[nodiscard]] bool ModelPrerolled(const ModelStream& stream) const;
  [[nodiscard]] const ModelStream* ModelMaster() const;
  absl::Status ModelEmit(PlayerState state,
                         std::optional<uint32_t> track_id = std::nullopt);
  absl::Status ModelUpdate();
  absl::Status ModelUpdateState();
  void RecordEvidence(const EvidenceRecord& record) const;
  void RecordState(PlayerState state, std::optional<uint32_t> track_id) const;
  void RecordClock();
  void RecordOutput(MediaTime from, MediaTime to);
  void RecordVideo(const ModelStream& stream, MediaTime to);
  void RecordAudio(const ModelStream& stream, MediaTime from, MediaTime to);
  void RecordIdleSilence();
  void DiscardOtherTracks(uint32_t track_id);
  PlayerConfig config_;
  SeekTicket ticket_;
  std::shared_ptr<PlayerCallbacks> callbacks_;
  std::shared_ptr<InstanceBudget> budget_;
  std::map<uint32_t, size_t> grants_;
  std::map<uint32_t, bool> ended_;
  std::map<uint32_t, OutputBounds> bounds_;
  std::vector<EncodedSample> samples_;
  std::vector<MediaFragment> fragments_;
  PlaybackSnapshot snapshot_;
  FakeFaults faults_;
  double rate_ = 1.0;
  bool preserves_pitch_ = true;
  int advances_ = 0;
  std::vector<double> rates_;
  std::vector<double> volumes_;
  std::vector<MediaTime> seeks_;
  std::vector<absl::Status> seek_failures_;
  std::vector<absl::Status> rate_failures_;
  std::vector<absl::Status> truncation_failures_;
  std::vector<absl::Status> timeline_failures_;
  std::vector<Timeline> timelines_;
  std::vector<DisplaySettings> display_updates_;
  std::vector<AudioSessionSettings> audio_session_updates_;
  size_t stop_failures_ = 0;
  size_t stop_calls_ = 0;
  size_t flush_calls_ = 0;
  std::optional<TimeDelta> truncation_guard_;
  bool deferred_end_reports_ = false;
  bool rejects_codec_change_ = false;
  std::vector<Truncation> truncations_;
  bool stopped_ = false;
  bool aggregate_ended_ = false;
  bool modelled_ = false;
  std::shared_ptr<EvidenceRecorder> recorder_;
  int64_t clock_value_ = 0;
  int64_t last_frame_start_ = 0;
  bool frame_taken_ = false;
  int audio_spans_ = 0;
  ModelPhase phase_ = ModelPhase::kPrerolling;
  std::vector<ModelStream> model_streams_;
  umbra::base::SequenceChecker sequence_;
};

class FakeDecoder final : public Decoder {
 public:
  FakeDecoder(StreamConfig config, SeekTicket ticket,
              std::shared_ptr<DecoderCallbacks> callbacks,
              FakeFaults faults = {});
  absl::Status WriteSamples(SeekTicket ticket,
                            std::span<const EncodedSample> samples) override;
  absl::Status EndOfStream(SeekTicket ticket) override;
  absl::Status Flush(SeekTicket ticket) override;
  absl::Status Stop() override;
  absl::Status RequestData(size_t count);

 private:
  absl::Status CheckRunning() const;
  absl::Status EmitOutput(MediaTime presentation_time);
  StreamConfig config_;
  SeekTicket ticket_;
  std::shared_ptr<DecoderCallbacks> callbacks_;
  FakeFaults faults_;
  std::optional<MediaTime> last_output_;
  std::optional<MediaTime> stale_output_;
  size_t grant_ = 0;
  bool ended_ = false;
  bool stopped_ = false;
  umbra::base::SequenceChecker sequence_;
};

class SourceCallBarrier {
 public:
  void Open();
  bool TryEnter();
  void Leave();
  bool Close();

 private:
  static constexpr uint32_t kClosed = uint32_t{1} << 31;
  static_assert(std::atomic<uint32_t>::is_always_lock_free);
  std::atomic<uint32_t> state_{kClosed};
};

class FakeVideoSink final : public VideoSink {
 public:
  absl::Status Start(std::shared_ptr<VideoFrameSource> frames) override;
  absl::Status SetBounds(OutputBounds bounds) override;
  absl::Status Stop() override;
  std::optional<DecodedVideoFrame> Vsync(MediaTime time);

 private:
  std::shared_ptr<VideoFrameSource> frames_;
  SourceCallBarrier source_calls_;
  bool stopped_ = false;
};

class FakeAudioSink final : public AudioSink {
 public:
  absl::Status Start(AudioInfo format,
                     std::shared_ptr<AudioSource> audio) override;
  [[nodiscard]] absl::StatusOr<TimeDelta> GetOutputLatency() const override;
  absl::Status Stop() override;
  size_t Render(std::span<uint8_t> destination);

 private:
  std::shared_ptr<AudioSource> audio_;
  SourceCallBarrier source_calls_;
  AudioInfo format_;
  std::atomic<bool> invalid_read_{false};
  bool stopped_ = false;
};

struct FakeLogEntry {
  LogLevel level;
  std::string message;
};

class FakePort : public Port {
 public:
  explicit FakePort(std::shared_ptr<ControlTaskRunner> runner,
                    FakeFaults faults = {}, bool modelled = false);
  [[nodiscard]] absl::StatusOr<PortLimits> GetLimits() const override;
  [[nodiscard]] BufferBudgets GetBufferBudgets() const override;
  void SetBufferBudgets(BufferBudgets budgets) { buffer_budgets_ = budgets; }
  [[nodiscard]] std::shared_ptr<CryptoProvider> GetCryptoProvider() override {
    return crypto_;
  }
  void SetCryptoProvider(std::shared_ptr<CryptoProvider> crypto) {
    crypto_ = std::move(crypto);
  }
  [[nodiscard]] DeviceMemorySignals GetDeviceMemorySignals() const override {
    return device_memory_;
  }
  void SetDeviceMemorySignals(DeviceMemorySignals signals) {
    device_memory_ = signals;
  }
  [[nodiscard]] std::shared_ptr<const SubtitleCharsetConverter>
  GetSubtitleCharsetConverter() const override {
    return subtitle_charset_converter_;
  }
  void SetSubtitleCharsetConverter(
      std::shared_ptr<const SubtitleCharsetConverter> converter) {
    subtitle_charset_converter_ = std::move(converter);
  }
  void SetDeferredEndReports(bool deferred) {
    deferred_end_reports_ = deferred;
  }
  absl::Status SetVideoOutput(void* native_window) override {
    if (video_outputs_ == nullptr) {
      return Port::SetVideoOutput(native_window);
    }
    video_outputs_->push_back(native_window);
    return video_output_status_;
  }
  void RecordVideoOutputs(std::shared_ptr<std::vector<void*>> outputs) {
    video_outputs_ = std::move(outputs);
  }
  void SetVideoOutputStatus(absl::Status status) {
    video_output_status_ = std::move(status);
  }
  void SetTruncationGuard(std::optional<TimeDelta> guard) {
    truncation_guard_ = guard;
  }
  void SetRejectsCodecChange(bool rejects) { rejects_codec_change_ = rejects; }
  void SetMayRefuseStart(bool may_refuse_start) {
    may_refuse_start_ = may_refuse_start;
  }
  void SetPlaybackRates(PlaybackRateSupport playback_rates) {
    playback_rates_ = playback_rates;
  }
  absl::StatusOr<std::unique_ptr<Player>> CreatePlayer(
      PlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks) override;
  FakePlayer* LatestPlayer() const { return budget_->latest; }
  size_t PlayersCreated() const { return budget_->created; }
  size_t ActivePlayers() const { return budget_->active; }
  void FailNextCreate(absl::Status status) {
    budget_->create_failures.push_back(std::move(status));
  }
  void FailNextPlayerSeek(absl::Status status) {
    budget_->first_seek_failures.push_back(std::move(status));
  }
  void OnPlayerDestroyed(absl::AnyInvocable<void() noexcept> callback) {
    budget_->on_player_destroyed = std::move(callback);
  }
  [[nodiscard]] absl::StatusOr<DecodingCapability> QueryDecoding(
      const CapabilityRequest& request) const override;
  [[nodiscard]] absl::StatusOr<bool> CanChangeType(
      const StreamConfig& from, const StreamConfig& to) const override;
  absl::StatusOr<std::vector<DecoderCandidate>> GetDecoderCandidates(
      StreamType type) const override;
  absl::StatusOr<std::unique_ptr<Decoder>> CreateDecoder(
      const DecoderCandidate& candidate, StreamConfig config, SeekTicket ticket,
      std::shared_ptr<DecoderCallbacks> callbacks) override;
  absl::StatusOr<std::unique_ptr<VideoSink>> CreateVideoSink(
      OutputMode mode) override;
  absl::StatusOr<std::unique_ptr<AudioSink>> CreateAudioSink() override;
  absl::StatusOr<std::shared_ptr<ControlTaskRunner>> CreateTaskRunner(
      TaskPriority priority, BlockingPolicy blocking) override;
  absl::Status SetControlTaskRunner(
      const std::shared_ptr<ControlTaskRunner>& runner) override;
  absl::Status Log(LogLevel level, std::string_view redacted_message) override;
  absl::Status SetMemoryPressureObserver(
      std::shared_ptr<MemoryPressureObserver> observer) override;
  [[nodiscard]] absl::StatusOr<CaptionPreferences> GetCaptionPreferences()
      const override;
  absl::Status SetCaptionPreferencesObserver(
      std::shared_ptr<CaptionPreferencesObserver> observer) override;
  [[nodiscard]] absl::StatusOr<AudioPreferences> GetAudioPreferences()
      const override;
  void SetAudioPreferences(AudioPreferences preferences);
  [[nodiscard]] absl::StatusOr<UrlPlayerCapabilities> GetUrlPlayerCapabilities()
      const override {
    return url_players_.GetCapabilities();
  }
  absl::StatusOr<std::unique_ptr<UrlPlayer>> CreateUrlPlayer(
      UrlPlayerConfig config,
      std::shared_ptr<PlayerCallbacks> callbacks) override {
    return url_players_.Create(std::move(config), std::move(callbacks));
  }
  [[nodiscard]] FakeUrlPlayerHost& UrlPlayers() { return url_players_; }
  absl::StatusOr<std::shared_ptr<HttpTransport>> GetHttpTransport() override;
  [[nodiscard]] std::vector<std::shared_ptr<ByteStreamProvider>>
  ByteStreamProviders() const override;
  [[nodiscard]] std::vector<std::shared_ptr<ElementaryStreamProvider>>
  ElementaryStreamProviders() const override;
  [[nodiscard]] absl::StatusOr<FallbackProbe> ProbeFallbackDemuxer(
      std::span<const uint8_t> window,
      std::string_view name_hint) const override;
  absl::StatusOr<std::unique_ptr<FallbackDemuxer>> OpenFallbackDemuxer(
      FallbackDemuxerRequest request,
      std::shared_ptr<FallbackByteSource> source,
      std::shared_ptr<FallbackDemuxerCallbacks> callbacks) override;
  absl::Status SignalMemoryPressure(MemoryPressure pressure);
  absl::Status SignalCaptionPreferences(CaptionPreferences preferences);
  std::vector<FakeLogEntry> Logs() const;
  [[nodiscard]] FakeHttpTransport& Http() { return *http_; }
  [[nodiscard]] FakeByteStreamProvider& ByteStreams() { return *byte_streams_; }
  [[nodiscard]] FakeElementaryStreamProvider& ElementaryStreams() {
    return *elementary_streams_;
  }

 private:
  std::shared_ptr<ControlTaskRunner> runner_;
  FakeFaults faults_;
  bool modelled_ = false;
  std::shared_ptr<InstanceBudget> budget_ = std::make_shared<InstanceBudget>();
  std::shared_ptr<MemoryPressureObserver> memory_observer_;
  std::shared_ptr<CaptionPreferencesObserver> caption_preferences_observer_;
  CaptionPreferences caption_preferences_;
  AudioPreferences audio_preferences_;
  BufferBudgets buffer_budgets_;
  DeviceMemorySignals device_memory_;
  bool rejects_codec_change_ = false;
  std::optional<TimeDelta> truncation_guard_;
  bool may_refuse_start_ = false;
  PlaybackRateSupport playback_rates_;
  bool deferred_end_reports_ = false;
  FakeUrlPlayerHost url_players_;
  mutable std::mutex hooks_mutex_;
  size_t memory_callbacks_ = 0;
  size_t caption_callbacks_ = 0;
  std::shared_ptr<CryptoProvider> crypto_;
  std::shared_ptr<const SubtitleCharsetConverter> subtitle_charset_converter_;
  std::shared_ptr<std::vector<void*>> video_outputs_;
  absl::Status video_output_status_;
  std::shared_ptr<FakeHttpTransport> http_ =
      std::make_shared<FakeHttpTransport>();
  std::shared_ptr<FakeByteStreamProvider> byte_streams_ =
      std::make_shared<FakeByteStreamProvider>(
          std::vector<std::string>{"fake", "fakes"});
  std::shared_ptr<FakeElementaryStreamProvider> elementary_streams_ =
      std::make_shared<FakeElementaryStreamProvider>(
          std::vector<std::string>{"fakeelem"});
  std::vector<FakeLogEntry> logs_;
  std::shared_ptr<FallbackByteSource> retained_fallback_source_;
  std::shared_ptr<FallbackDemuxerCallbacks> retained_fallback_callbacks_;
};

}

#endif
