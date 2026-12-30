#ifndef UMBRA_PIPELINE_INTERSTITIAL_SPLICER_H_
#define UMBRA_PIPELINE_INTERSTITIAL_SPLICER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/pipeline/sample_source.h"

namespace umbra::pipeline {

struct SpliceAssetSpec {
  std::string uri;
  penumbra::TimeDelta declared_duration = penumbra::TimeDelta::Unknown();
};

struct SpliceBreak {
  std::string id;
  penumbra::MediaTime start = penumbra::MediaTime::Unknown();
  penumbra::TimeDelta resume_offset = penumbra::TimeDelta::Zero();
  penumbra::TimeDelta playout_limit = penumbra::TimeDelta::Unknown();
};

enum class SpliceEventType : std::uint8_t {
  kBreakStarted,
  kAssetStarted,
  kAssetEnded,
  kAssetFailed,
  kBreakEnded,
};

struct SpliceEvent {
  SpliceEventType type = SpliceEventType::kBreakStarted;
  std::string break_id;
  std::size_t asset_index = 0;
  std::string uri;
  penumbra::MediaTime presentation_start = penumbra::MediaTime::Unknown();
  penumbra::MediaTime presentation_end = penumbra::MediaTime::Unknown();
  penumbra::MediaTime primary_resume = penumbra::MediaTime::Unknown();
  std::string message;
};

enum class SpliceStage : std::uint8_t {
  kExpected,
  kResolved,
  kCancelled,
  kActive,
  kDone,
};

struct SpliceBreakState {
  std::string id;
  SpliceStage stage = SpliceStage::kExpected;
  penumbra::MediaTime presentation_start = penumbra::MediaTime::Unknown();
  penumbra::MediaTime presentation_end = penumbra::MediaTime::Unknown();
  penumbra::MediaTime primary_resume = penumbra::MediaTime::Unknown();
};

using SpliceAssetSourceFactory =
    std::function<std::unique_ptr<SampleSource>(const std::string& uri)>;
using SpliceObserver = std::function<void(const SpliceEvent&)>;

struct SpliceOptions {
  SpliceAssetSourceFactory asset_source;
  SpliceObserver observer;
  std::size_t batch_samples = 32;
};

class InterstitialSplicer final : public SampleSource {
 public:
  InterstitialSplicer(std::unique_ptr<SampleSource> primary,
                      SpliceOptions options);
  InterstitialSplicer(const InterstitialSplicer&) = delete;
  InterstitialSplicer& operator=(const InterstitialSplicer&) = delete;
  ~InterstitialSplicer() override;

  [[nodiscard]] absl::Status Expect(SpliceBreak spliced);
  [[nodiscard]] absl::Status Resolve(std::string_view id,
                                     std::vector<SpliceAssetSpec> assets);
  [[nodiscard]] absl::Status Cancel(std::string_view id);
  void SetLanguages(std::string audio, std::string text);
  [[nodiscard]] std::vector<SpliceBreakState> Breaks() const;

  void Open(std::shared_ptr<SampleSink> sink) override;
  void RequestSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                      size_t max_samples) override;
  [[nodiscard]] SeekPoint ResolveSeek(penumbra::MediaTime position,
                                      SeekMode mode,
                                      FastSeekSnap snap) const override;
  [[nodiscard]] bool ScansForAccessPoints() const override;
  [[nodiscard]] bool ResolveSeekByScanning(
      penumbra::MediaTime position, FastSeekSnap snap,
      std::function<void(SeekPoint)> resolved) override;
  void Seek(penumbra::SeekTicket ticket,
            penumbra::MediaTime decode_position) override;
  [[nodiscard]] bool SelectAudioTrack(std::string_view id) override;
  [[nodiscard]] bool SelectVideoTrack(std::string_view id) override;
  [[nodiscard]] bool ClearVideoTrackSelection() override;
  [[nodiscard]] size_t QueuedVideoContinuation() const override;
  [[nodiscard]] std::shared_ptr<SampleLedger> Ledger() const override;
  [[nodiscard]] bool RestartTrack(penumbra::SeekTicket ticket,
                                  uint32_t track_id,
                                  const TrackRestart& window) override;
  [[nodiscard]] VideoReplacement VideoReplacementBelow(int32_t height) override;
  void OnOutputConditionsChanged() override;
  [[nodiscard]] std::string SelectedAudioTrackId() const override;
  [[nodiscard]] std::string SelectedVideoTrackId() const override;
  [[nodiscard]] std::optional<penumbra::TransportStatistics>
  GetTransportStatistics() const override;
  [[nodiscard]] std::optional<absl::Time> DateAt(
      penumbra::MediaTime position) const override;
  [[nodiscard]] std::optional<absl::Time> TimelineStartDate() const override;
  void SetMediaLoading(bool enabled) override;
  void Close() override;

 private:
  class Impl;
  std::shared_ptr<Impl> impl_;
};

}

#endif
