#ifndef UMBRA_UI_UI_PLAYER_H_
#define UMBRA_UI_UI_PLAYER_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/base/error_catalogue.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/types.h"

namespace umbra::ui {

enum class PlayerSignal : std::uint8_t {
  kLoadStart,
  kEmptied,
  kCanPlay,
  kPlaying,
  kPause,
  kWaiting,
  kSeeking,
  kSeeked,
  kTimeUpdate,
  kDurationChange,
  kProgress,
  kVolumeChange,
  kRateChange,
  kEnded,
  kError,
  kTracksChanged,
  kPlayRejected,
  kLiveEdgeChange,
  kResize,
  kWarning,
  kConnection
};

struct PlayerSample {
  bool has_source = false;
  bool loading = true;
  bool can_play = false;
  bool paused = true;
  bool ended = false;
  bool seeking = false;
  bool duration_known = false;
  bool live = false;
  bool at_live_edge = false;
  bool muted = false;
  bool growing_live_window = false;
  bool dvr_enabled = true;
  Micros position_us = 0;
  Micros duration_us = 0;
  std::optional<TimeRange> seekable;
  std::vector<TimeRange> buffered;
  double volume = 1;
  double rate = 1;
  double resample_ratio = 1;
  std::optional<base::ErrorCode> error;
  ErrorFacts error_facts = {};
  std::optional<PlaybackWarned> warning;
  std::optional<ConnectionLoss> connection;
  std::optional<PictureGeometry> picture;
};

struct AudioOption {
  std::string id;
  std::string label;
  std::string language;
  bool selected = false;
  friend bool operator==(const AudioOption&, const AudioOption&) = default;
};

struct QualityOption {
  std::string id;
  std::string label;
  std::int32_t height = 0;
  std::int64_t bitrate_bps = 0;
  std::int32_t width = 0;
  double frame_rate = 0;
  QualityCodec codec = QualityCodec::kUnknown;
  QualityRange range = QualityRange::kSdr;
  bool playable = true;
  bool current = false;
  friend bool operator==(const QualityOption&, const QualityOption&) = default;
};

enum class TextOptionKind : std::uint8_t { kSubtitles, kCaptions };

struct TextOption {
  std::string id;
  std::string label;
  std::string language;
  TextOptionKind kind = TextOptionKind::kSubtitles;
  bool showing = false;
  friend bool operator==(const TextOption&, const TextOption&) = default;
};

struct TrackCatalogue {
  std::vector<AudioOption> audio;
  std::vector<QualityOption> quality;
  std::vector<TextOption> text;
  double rate = 1;
  std::vector<Chapter> chapters;
  VideoChoice video = {};
  bool hdr_output_allowed = true;
  friend bool operator==(const TrackCatalogue&,
                         const TrackCatalogue&) = default;
};

class UiPlayer {
 public:
  class Observer {
   public:
    virtual void OnPlayerSignal(PlayerSignal signal) = 0;

   protected:
    ~Observer() = default;
  };

  UiPlayer() = default;
  UiPlayer(const UiPlayer&) = delete;
  UiPlayer& operator=(const UiPlayer&) = delete;
  virtual ~UiPlayer() = default;

  virtual void SetObserver(Observer* observer) = 0;
  virtual void Play() = 0;
  virtual void Pause() = 0;
  virtual void Seek(Micros position_us, bool precise) = 0;
  virtual void HoldForScrub(bool held) = 0;
  virtual void SetVolume(double volume) = 0;
  virtual void SetMuted(bool muted) = 0;
  [[nodiscard]] virtual bool SelectAudio(std::string_view id) = 0;
  [[nodiscard]] virtual bool SelectQuality(std::string_view id) = 0;
  [[nodiscard]] virtual bool SelectAutomaticQuality() = 0;
  [[nodiscard]] virtual bool SetVideoChoice(const VideoChoice& choice) = 0;
  [[nodiscard]] virtual bool SelectText(std::string_view id) = 0;
  virtual void HideText() = 0;
  virtual void SetRate(double rate) = 0;
  virtual bool SeekToLive() = 0;
  [[nodiscard]] virtual PlayerSample Sample() const = 0;
  [[nodiscard]] virtual TrackCatalogue Tracks() const = 0;
};

}

#endif
