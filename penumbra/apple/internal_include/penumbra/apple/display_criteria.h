#ifndef PENUMBRA_APPLE_DISPLAY_CRITERIA_H_
#define PENUMBRA_APPLE_DISPLAY_CRITERIA_H_

#include <cstdint>
#include <memory>
#include <optional>

#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {

enum class DynamicRange : uint8_t { kSdr, kHdr10, kHlg, kDolbyVision };

struct DisplayMatchSettings {
  bool match_frame_rate = true;
  bool match_dynamic_range = true;

  friend constexpr bool operator==(const DisplayMatchSettings&,
                                   const DisplayMatchSettings&) = default;
};

struct DisplayCriteria {
  double refresh_rate_hz = 0.0;
  DynamicRange dynamic_range = DynamicRange::kSdr;
  CodecId codec = CodecId::kUnknown;
  int32_t width = 0;
  int32_t height = 0;

  friend constexpr bool operator==(const DisplayCriteria&,
                                   const DisplayCriteria&) = default;
};

DynamicRange DynamicRangeOf(const VideoInfo& video);

std::optional<DisplayCriteria> PlanDisplayCriteria(
    const StreamInfo& stream, const DisplayMatchSettings& settings);

class DisplayManager {
 public:
  virtual ~DisplayManager() = default;
  [[nodiscard]] virtual bool IsCriteriaMatchingEnabled() const = 0;
  virtual void SetPreferredCriteria(
      const std::optional<DisplayCriteria>& criteria) = 0;
};

class DisplayCriteriaController {
 public:
  explicit DisplayCriteriaController(std::shared_ptr<DisplayManager> manager);
  ~DisplayCriteriaController();

  DisplayCriteriaController(const DisplayCriteriaController&) = delete;
  DisplayCriteriaController& operator=(const DisplayCriteriaController&) =
      delete;

  void OnPlay(const StreamInfo& video, const DisplayMatchSettings& settings);
  void OnStop();

  [[nodiscard]] const std::optional<DisplayCriteria>& Applied() const {
    return applied_;
  }

 private:
  std::shared_ptr<DisplayManager> manager_;
  std::optional<DisplayCriteria> applied_;
};

}

#endif
