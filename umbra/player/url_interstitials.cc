#include "umbra/player/url_interstitials.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/player/ad_breaks.h"
#include "umbra/player/ad_seek_policy.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::player::internal {
namespace {

double Seconds(penumbra::MediaTime value) {
  if (!value.is_finite()) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  return static_cast<double>(value.InMicroseconds()) / 1'000'000.0;
}

AdBreakInfo PublicBreak(const penumbra::UrlInterstitial& marker) {
  const double start = Seconds(marker.start);
  return {.id = marker.id,
          .start = start,
          .end = Seconds(marker.start + marker.duration),
          .content_start = start,
          .content_resume = Seconds(marker.start + marker.resume_offset),
          .restrict_skip = marker.restrict_skip,
          .restrict_jump = marker.restrict_jump};
}

}

const penumbra::UrlInterstitial* UrlInterstitials::Find(
    const std::string& id) const {
  const auto marker =
      std::ranges::find(schedule_, id, &penumbra::UrlInterstitial::id);
  return marker == schedule_.end() ? nullptr : &*marker;
}

void UrlInterstitials::Interrupt() {
  have_report_ = false;
  CancelActive();
  schedule_.clear();
}

void UrlInterstitials::CancelActive() {
  if (active_) {
    const auto* marker = Find(*active_);
    if (marker != nullptr && marker->restrict_jump &&
        std::ranges::find(pending_, *active_) == pending_.end()) {
      pending_.push_back(*active_);
    }
  }
  active_.reset();
  elapsed_ = penumbra::MediaTime::Unknown();
}

void UrlInterstitials::Update(const penumbra::UrlMediaDescription& report) {
  have_report_ = true;
  const bool changed = schedule_ != report.interstitials;
  if (changed) {
    schedule_ = report.interstitials;
  }
  auto next = report.active_interstitial_id;
  if (next && Find(*next) == nullptr) {
    next.reset();
  }
  if (active_ && active_ != next) {
    played_.insert(*active_);
  }
  if (changed && report.live) {
    std::erase_if(
        played_, [this](const std::string& id) { return Find(id) == nullptr; });
  }
  active_ = std::move(next);
  elapsed_ =
      active_ ? report.interstitial_time : penumbra::MediaTime::Unknown();
}

std::vector<AdBreakInfo> UrlInterstitials::Breaks() const {
  std::vector<AdBreakInfo> result;
  result.reserve(schedule_.size());
  std::ranges::transform(schedule_, std::back_inserter(result), PublicBreak);
  return result;
}

std::optional<AdBreakInfo> UrlInterstitials::ActiveBreak() const {
  if (!active_) {
    return std::nullopt;
  }
  return PublicBreak(*Find(*active_));
}

std::optional<penumbra::MediaTime> UrlInterstitials::CrossedBySeek(
    penumbra::MediaTime from, penumbra::MediaTime target,
    settings::AdsSeekPlaySkippedBreaks policy) {
  resume_.reset();
  if (!from.is_finite() || !target.is_finite()) {
    pending_.clear();
    return std::nullopt;
  }
  std::vector<const penumbra::UrlInterstitial*> crossed;
  for (const auto& marker : schedule_) {
    const bool awaiting_mandatory_break =
        marker.restrict_jump &&
        std::ranges::find(pending_, marker.id) != pending_.end();
    const bool starting_mandatory_break =
        marker.restrict_jump && marker.start == from && target > from;
    if ((marker.start > from || starting_mandatory_break ||
         awaiting_mandatory_break) &&
        marker.start <= target && !played_.contains(marker.id) &&
        marker.id != active_) {
      crossed.push_back(&marker);
    }
  }
  pending_.clear();
  std::ranges::stable_sort(crossed, {}, &penumbra::UrlInterstitial::start);
  for (const auto* marker : crossed) {
    if (PlayCrossedBreak(policy, active_.has_value(), marker == crossed.back(),
                         marker->restrict_jump)) {
      pending_.push_back(marker->id);
    } else if (!active_) {
      played_.insert(marker->id);
    }
  }
  if (pending_.empty()) {
    return std::nullopt;
  }
  resume_ = target;
  redirected_to_ = Find(pending_.front())->start;
  return redirected_to_;
}

std::optional<penumbra::MediaTime> UrlInterstitials::ContinueSeek(
    penumbra::MediaTime current) {
  if (!resume_ || active_ || !have_report_) {
    return std::nullopt;
  }
  const auto completed = [this](const std::string& id) {
    return played_.contains(id) || Find(id) == nullptr;
  };
  const auto old_size = pending_.size();
  const auto remaining = std::ranges::find_if_not(pending_, completed);
  pending_.erase(pending_.begin(), remaining);
  if (pending_.empty()) {
    const auto target = *resume_;
    resume_.reset();
    return std::max(target, current);
  }
  const auto next = Find(pending_.front())->start;
  if (old_size == pending_.size() && next == redirected_to_) {
    return std::nullopt;
  }
  redirected_to_ = next;
  return next;
}

}
