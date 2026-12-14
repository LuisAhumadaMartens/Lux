#ifndef PENUMBRA_APPLE_PICTURE_IN_PICTURE_MODEL_H_
#define PENUMBRA_APPLE_PICTURE_IN_PICTURE_MODEL_H_

#include "penumbra/apple/now_playing_controller.h"

namespace penumbra::apple {

struct PictureInPictureConfig {
  bool enabled = true;
  bool start_automatically_from_inline = false;
};

struct PictureInPictureTimeline {
  double duration_seconds = 0.0;
  double seekable_start_seconds = 0.0;
  double seekable_end_seconds = 0.0;
  bool live = false;
  bool seekable = true;
  bool seek_locked = false;
  bool playing = false;
};

struct PictureInPictureTimeRange {
  double start_seconds = 0.0;
  double duration_seconds = 0.0;
  bool indefinite = false;
};

enum class PictureInPictureSkipResult {
  kSkipped,
  kClamped,
  kRejected,
};

[[nodiscard]] PictureInPictureTimeRange ComputePictureInPictureTimeRange(
    const PictureInPictureTimeline& timeline);

class PictureInPictureModel {
 public:
  PictureInPictureModel(const PictureInPictureConfig& config,
                        TransportControl& transport);
  PictureInPictureModel(const PictureInPictureModel&) = delete;
  PictureInPictureModel& operator=(const PictureInPictureModel&) = delete;
  ~PictureInPictureModel() = default;

  void UpdateTimeline(const PictureInPictureTimeline& timeline);

  [[nodiscard]] bool CanStart() const;
  [[nodiscard]] bool StartsAutomaticallyFromInline() const;
  [[nodiscard]] PictureInPictureTimeRange TimeRange() const;
  [[nodiscard]] bool PlaybackPaused() const { return !timeline_.playing; }
  [[nodiscard]] bool SkipAllowed() const;

  void SetPlaying(bool playing);
  PictureInPictureSkipResult SkipByInterval(double delta_seconds);

 private:
  PictureInPictureConfig config_;
  TransportControl& transport_;
  PictureInPictureTimeline timeline_;
  bool has_timeline_ = false;
};

}

#endif
