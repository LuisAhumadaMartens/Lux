#include "lux/desktop_ui/ad_motion.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/layout.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

constexpr float kUsPerMs = 1000;
constexpr float kCrossMs = 100;
constexpr float kWavesFromMs = 60;
constexpr float kWavesMs = 200;
constexpr float kWavesScale = 0.6F;
constexpr float kIconFromMs = 700;
constexpr float kIconMs = 180;
constexpr float kRoomFromMs = 780;
constexpr float kLineMs = 340;
constexpr float kFadeMs = 200;
constexpr float kLineSolidAt = 0.3F;
constexpr float kSlashGoneAt = 0.4F;
constexpr float kWordFrom = 0.42F;
constexpr float kWordOffset = 0.29F;
constexpr std::int64_t kSoundUs = 1'120'000;
constexpr std::int64_t kRefitUs = 880'000;
constexpr std::int64_t kHeadStartUs = 60'000;
constexpr std::int64_t kLineUs = 340'000;
constexpr std::int64_t kFadeUs = 200'000;
constexpr CubicBezier kLineEase{.x1 = 0.4, .y1 = 0, .x2 = 0.2, .y2 = 1};
constexpr CubicBezier kWavesEase{.x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
constexpr CubicBezier kIconEase{.x1 = 0.42, .y1 = 0, .x2 = 0.58, .y2 = 1};
constexpr std::size_t kSoundParts = 2;

float Progress(float elapsed_ms, float from_ms, float length_ms, bool reduced) {
  if (reduced) {
    return elapsed_ms < from_ms ? 0.0F : 1.0F;
  }
  return std::clamp((elapsed_ms - from_ms) / length_ms, 0.0F, 1.0F);
}

float ElapsedMs(std::int64_t now_us, std::int64_t since_us) {
  return static_cast<float>(now_us - since_us) / kUsPerMs;
}

void BeginAt(std::int64_t since, bool was, bool is,
             std::optional<std::int64_t>& start) {
  if (is && !was) {
    start = since;
  }
}

std::vector<std::size_t> Paths(const umbra::theme::SvgIcon& icon) {
  std::vector<std::size_t> paths;
  for (std::size_t index = 0; index < icon.nodes.size(); ++index) {
    if (!icon.nodes[index].commands.empty()) {
      paths.push_back(index);
    }
  }
  return paths;
}

std::shared_ptr<const umbra::theme::SvgIcon> Without(umbra::theme::SvgIcon icon,
                                                     std::size_t removed) {
  icon.nodes.erase(icon.nodes.begin() + static_cast<std::ptrdiff_t>(removed));
  for (umbra::theme::SvgNode& node : icon.nodes) {
    if (node.parent.has_value() && *node.parent > removed) {
      --*node.parent;
    }
  }
  return std::make_shared<const umbra::theme::SvgIcon>(std::move(icon));
}

std::optional<AdSoundShape> SplitSound(const IconSet& icons, IconId sounding) {
  const auto on = icons.find(std::string(IconName(sounding)));
  const auto off = icons.find(std::string(IconName(IconId::kVolumeOff)));
  if (on == icons.end() || off == icons.end()) {
    return std::nullopt;
  }
  const std::vector<std::size_t> parts = Paths(on->second);
  const std::vector<std::size_t> crossed = Paths(off->second);
  if (parts.size() != kSoundParts || crossed.size() != kSoundParts) {
    return std::nullopt;
  }
  return AdSoundShape{.speaker = Without(on->second, parts.back()),
                      .waves = Without(on->second, parts.front()),
                      .cross = Without(off->second, crossed.front())};
}

bool Continues(std::string_view text, std::size_t index) {
  constexpr unsigned char kMask = 0xC0;
  constexpr unsigned char kContinuation = 0x80;
  return index < text.size() &&
         (static_cast<unsigned char>(text[index]) & kMask) == kContinuation;
}

bool Runs(const std::optional<std::int64_t>& since, std::int64_t now_us,
          std::int64_t length_us) {
  return since.has_value() && now_us < *since + length_us;
}

}

AdSoundShapes SplitSoundIcons(const IconSet& icons) {
  return {.loud = SplitSound(icons, IconId::kVolumeOn),
          .low = SplitSound(icons, IconId::kVolumeLow)};
}

std::optional<AdLabelParts> SplitAdLabel(std::string_view full,
                                         std::string_view brief) {
  const std::size_t most = std::min(full.size(), brief.size());
  std::size_t head = 0;
  while (head < most && full[head] == brief[head]) {
    ++head;
  }
  while (head > 0 && (Continues(full, head) || Continues(brief, head))) {
    --head;
  }
  std::size_t tail = 0;
  while (tail < most - head &&
         full[full.size() - 1 - tail] == brief[brief.size() - 1 - tail]) {
    ++tail;
  }
  while (tail > 0 && Continues(full, full.size() - tail)) {
    --tail;
  }
  if (head == 0 || tail == 0 || full.size() == head + tail ||
      brief.size() == head + tail) {
    return std::nullopt;
  }
  return AdLabelParts{
      .head = std::string(full.substr(0, head)),
      .word = std::string(full.substr(head, full.size() - head - tail)),
      .slash = std::string(brief.substr(head, brief.size() - head - tail)),
      .tail = std::string(full.substr(full.size() - tail))};
}

AdSoundPose AdSoundPoseAt(float elapsed_ms, bool reduced) {
  const float waves = EvaluateEasing(
      kWavesEase, Progress(elapsed_ms, kWavesFromMs, kWavesMs, reduced));
  return {
      .cross = 1 - Progress(elapsed_ms, 0, kCrossMs, reduced),
      .waves = waves,
      .waves_scale = kWavesScale + ((1 - kWavesScale) * waves),
      .icon = 1 - EvaluateEasing(kIconEase, Progress(elapsed_ms, kIconFromMs,
                                                     kIconMs, reduced)),
      .line = EvaluateEasing(
          kLineEase, Progress(elapsed_ms, kRoomFromMs, kLineMs, reduced))};
}

AdOpeningPose AdOpeningPoseAt(float elapsed_ms) {
  const float open =
      EvaluateEasing(kLineEase, Progress(elapsed_ms, 0, kLineMs, false));
  const float closed = 1 - open;
  AdOpeningPose pose{.closed = closed,
                     .slash = std::max(0.0F, 1 - (open / kSlashGoneAt)),
                     .word = 0,
                     .word_closed = 0};
  if (open < kWordFrom) {
    pose.word_closed = 0.5F + ((kWordOffset - 0.5F) * open / kWordFrom);
  } else {
    pose.word = 1 - (closed / (1 - kWordFrom));
    pose.word_closed = kWordOffset * closed / (1 - kWordFrom);
  }
  return pose;
}

void AdBarMotion::Reset() { *this = AdBarMotion(); }

void AdBarMotion::Follow(const umbra::ui::ViewModel& view_model,
                         const Layout& last, Size viewport,
                         std::int64_t now_us) {
  const umbra::ui::ModesSection& modes = view_model.modes;
  const umbra::ui::ControlView* mute = umbra::ui::FindControl(
      view_model.controls.controls, umbra::ui::ControlId::kMute);
  if (!modes.ad_active) {
    Reset();
    return;
  }
  std::string context = absl::StrCat(viewport.width, "x", viewport.height, ",",
                                     modes.ad_pod_index, "/", modes.ad_pod_size,
                                     ",", static_cast<int>(modes.layout));
  if (context != context_) {
    Reset();
    context_ = std::move(context);
  }
  const bool leads = mute != nullptr && mute->leads_ads;
  if (!leads || mute->visible) {
    sound_us_.reset();
  } else if (speaker_shown_ && mute->icon_token != "icon.volume_off" &&
             last.ad_bar.has_value()) {
    sound_us_ = now_us;
    steps_ = last.ad_bar->steps;
    gave_way_ = last.ad_bar->gave_way;
    line_us_.reset();
    time_us_.reset();
    label_us_.reset();
    opening_us_.reset();
  }
  speaker_shown_ = leads && mute->visible;
  if (sound_us_.has_value() &&
      now_us - *sound_us_ >= (gave_way_ ? kRefitUs : kSoundUs)) {
    sound_us_.reset();
    refitted_early_ = gave_way_;
  }
}

void AdBarMotion::Settle(const Layout& layout, std::int64_t now_us,
                         bool reduced) {
  if (!layout.ad_bar.has_value()) {
    Reset();
    return;
  }
  const std::optional<AdLabels>& labels = layout.ad_bar->labels;
  const Shown now{
      .line = layout.ad_track.has_value() && !layout.ad_track->track.Empty(),
      .time = layout.ad_track.has_value() && layout.ad_track->clock.width > 0,
      .label = labels.has_value(),
      .shortened = labels.has_value() && labels->shortened};
  if (shown_.has_value() && !reduced) {
    const std::int64_t since = now_us - (refitted_early_ ? kHeadStartUs : 0);
    if (refitted_early_) {
      BeginAt(since, shown_->line, now.line, line_us_);
      BeginAt(since, shown_->time, now.time, time_us_);
      BeginAt(since, shown_->label, now.label, label_us_);
    }
    if (shown_->shortened && now.label && !now.shortened) {
      opening_us_ = since;
      opening_moves_time_ = shown_->time;
    } else if (now.shortened) {
      opening_us_.reset();
    }
  }
  refitted_early_ = false;
  shown_ = now;
}

std::optional<int> AdBarMotion::HeldSteps() const {
  return sound_us_.has_value() ? std::optional<int>(steps_) : std::nullopt;
}

AdBarPose AdBarMotion::PoseAt(std::int64_t now_us, bool reduced) const {
  AdBarPose pose;
  if (sound_us_.has_value()) {
    pose.speaker = AdSoundPoseAt(ElapsedMs(now_us, *sound_us_), reduced);
  }
  if (line_us_.has_value() && Runs(line_us_, now_us, kLineUs)) {
    pose.line = EvaluateEasing(
        kLineEase, Progress(ElapsedMs(now_us, *line_us_), 0, kLineMs, false));
    pose.line_alpha = std::min(1.0F, pose.line / kLineSolidAt);
  }
  const auto fade = [&](const std::optional<std::int64_t>& since) {
    return since.has_value() && Runs(since, now_us, kFadeUs)
               ? EvaluateEasing(kLineEase, Progress(ElapsedMs(now_us, *since),
                                                    0, kFadeMs, false))
               : 1.0F;
  };
  pose.time_alpha = fade(time_us_);
  pose.label_alpha = fade(label_us_);
  if (opening_us_.has_value() && Runs(opening_us_, now_us, kLineUs)) {
    pose.opening = AdOpeningPoseAt(ElapsedMs(now_us, *opening_us_));
    pose.opening->moves_time = opening_moves_time_;
  }
  return pose;
}

bool AdBarMotion::Active(std::int64_t now_us) const {
  return sound_us_.has_value() || Runs(line_us_, now_us, kLineUs) ||
         Runs(time_us_, now_us, kFadeUs) || Runs(label_us_, now_us, kFadeUs) ||
         Runs(opening_us_, now_us, kLineUs);
}

}
