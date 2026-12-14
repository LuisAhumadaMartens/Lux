#include "umbra/abr/link_meter.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "absl/time/time.h"

namespace umbra::abr {

namespace {

std::uint64_t SaturatingAdd(std::uint64_t left, std::uint64_t right) {
  if (right > std::numeric_limits<std::uint64_t>::max() - left) {
    return std::numeric_limits<std::uint64_t>::max();
  }
  return left + right;
}

}

LinkMeter::LinkMeter(std::uint64_t min_sample_bytes)
    : min_sample_bytes_(std::max<std::uint64_t>(min_sample_bytes, 1)) {}

absl::Duration LinkMeter::Clip(absl::Duration at) const {
  return floor_.has_value() ? std::max(at, *floor_) : at;
}

void LinkMeter::OnBytes(std::uint64_t transfer, std::uint64_t bytes,
                        absl::Duration arrival) {
  auto [found, inserted] =
      active_.try_emplace(transfer, Active{.busy_from = Clip(arrival)});
  if (!inserted) {
    found->second.busy_from = std::min(found->second.busy_from, Clip(arrival));
  }
  found->second.window_bytes = SaturatingAdd(found->second.window_bytes, bytes);
  window_bytes_ = SaturatingAdd(window_bytes_, bytes);
}

std::optional<LinkSample> LinkMeter::OnComplete(
    std::uint64_t transfer, const LinkTransferTiming& timing) {
  if (timing.cache_hit) {
    return OnExcluded(transfer);
  }
  Classify(transfer, false);
  const auto found = active_.find(transfer);
  const bool measured =
      timing.network_interval.has_value() &&
      timing.network_interval->end > timing.network_interval->start;
  const bool whole = measured || timing.coarse_timing;
  absl::Duration begin =
      measured ? timing.network_interval->start : timing.response_start;
  const absl::Duration end =
      measured ? timing.network_interval->end : timing.completion;
  if (found != active_.end()) {
    if (begin > end) {
      begin = found->second.busy_from;
    } else if (!measured) {
      begin = std::min(begin, found->second.busy_from);
    }
    if (whole) {
      KeepBytesInsideWindow(found->second, begin, end);
    }
    active_.erase(found);
  } else if (begin > end) {
    begin = end;
  }
  finished_.push_back(
      Interval{.transfer = transfer, .begin = Clip(begin), .end = Clip(end)});
  time_to_first_byte_ = std::max(timing.response_start - timing.request_start,
                                 absl::ZeroDuration());
  if (awaiting_) {
    SettleAwaited();
  } else if (window_bytes_ >= min_sample_bytes_) {
    if (!whole) {
      FinishWindow(false);
    } else if (!AwaitContributors()) {
      FinishWindow(true);
    }
  }
  return Release();
}

std::optional<LinkSample> LinkMeter::OnExcluded(std::uint64_t transfer) {
  Classify(transfer, true);
  const auto found = active_.find(transfer);
  if (found != active_.end()) {
    window_bytes_ -= std::min(window_bytes_, found->second.window_bytes);
    active_.erase(found);
  }
  SettleAwaited();
  return Release();
}

void LinkMeter::OnAbandoned(std::uint64_t transfer, absl::Duration at) {
  Classify(transfer, false);
  const auto found = active_.find(transfer);
  if (found == active_.end()) {
    return;
  }
  finished_.push_back(Interval{.transfer = transfer,
                               .begin = Clip(found->second.busy_from),
                               .end = Clip(at)});
  active_.erase(found);
  SettleAwaited();
}

void LinkMeter::Reset() {
  floor_.reset();
  awaiting_ = false;
  time_to_first_byte_ = absl::ZeroDuration();
  window_bytes_ = 0;
  active_.clear();
  finished_.clear();
  closed_.clear();
}

std::uint64_t LinkMeter::PendingBytes() const {
  std::uint64_t total = window_bytes_;
  for (const ClosedWindow& window : closed_) {
    total = SaturatingAdd(total, window.bytes);
  }
  return total;
}

std::vector<LinkMeter::Interval> LinkMeter::OpenIntervals(
    absl::Duration now) const {
  std::vector<Interval> intervals;
  intervals.reserve(finished_.size() + active_.size());
  for (const Interval& interval : finished_) {
    if (interval.end > interval.begin) {
      intervals.push_back(interval);
    }
  }
  for (const auto& [transfer, active] : active_) {
    const absl::Duration begin = Clip(active.busy_from);
    if (now > begin) {
      intervals.push_back(
          Interval{.transfer = transfer, .begin = begin, .end = now});
    }
  }
  return intervals;
}

void LinkMeter::KeepBytesInsideWindow(Active& active, absl::Duration begin,
                                      absl::Duration end) {
  if (!floor_.has_value() || begin >= *floor_) {
    return;
  }
  std::uint64_t kept = 0;
  if (end > *floor_) {
    const double share = absl::FDivDuration(end - *floor_, end - begin);
    kept = std::min(active.window_bytes,
                    static_cast<std::uint64_t>(
                        static_cast<double>(active.window_bytes) * share));
  }
  window_bytes_ -= std::min(window_bytes_, active.window_bytes - kept);
  active.window_bytes = kept;
}

bool LinkMeter::AwaitContributors() {
  for (auto& [transfer, active] : active_) {
    if (active.window_bytes > 0) {
      active.awaited = true;
      awaiting_ = true;
    }
  }
  return awaiting_;
}

void LinkMeter::SettleAwaited() {
  if (!awaiting_ || std::ranges::any_of(active_, [](const auto& entry) {
        return entry.second.awaited;
      })) {
    return;
  }
  awaiting_ = false;
  FinishWindow(true);
}

void LinkMeter::FinishWindow(bool completed_only) {
  std::uint64_t sample_bytes = window_bytes_;
  if (completed_only) {
    for (const auto& [transfer, active] : active_) {
      sample_bytes -= std::min(sample_bytes, active.window_bytes);
    }
  }
  if (sample_bytes < min_sample_bytes_ || finished_.empty()) {
    return;
  }
  const absl::Duration end =
      std::ranges::max_element(finished_, {}, &Interval::end)->end;
  std::vector<Interval> intervals =
      completed_only ? finished_ : OpenIntervals(end);
  if (UnionLength(intervals) <= absl::ZeroDuration()) {
    return;
  }
  ClosedWindow window;
  window.floor = floor_;
  window.time_to_first_byte = time_to_first_byte_;
  window.bytes = sample_bytes;
  window.intervals = std::move(intervals);
  if (!completed_only) {
    for (auto& [transfer, active] : active_) {
      if (active.window_bytes > 0) {
        window.unclassified.emplace(transfer, active.window_bytes);
      }
      active.busy_from = std::max(active.busy_from, end);
      active.window_bytes = 0;
    }
  }
  closed_.push_back(std::move(window));
  floor_ = end;
  window_bytes_ -= sample_bytes;
  finished_.clear();
}

absl::Duration LinkMeter::UnionLength(std::vector<Interval> intervals) {
  std::ranges::sort(intervals, {}, &Interval::begin);
  absl::Duration total = absl::ZeroDuration();
  std::optional<Interval> open;
  for (const Interval& interval : intervals) {
    if (interval.end <= interval.begin) {
      continue;
    }
    if (open.has_value() && interval.begin <= open->end) {
      open->end = std::max(open->end, interval.end);
      continue;
    }
    if (open.has_value()) {
      total += open->end - open->begin;
    }
    open = interval;
  }
  if (open.has_value()) {
    total += open->end - open->begin;
  }
  return total;
}

void LinkMeter::Classify(std::uint64_t transfer, bool cache_hit) {
  for (ClosedWindow& window : closed_) {
    const auto found = window.unclassified.find(transfer);
    if (found == window.unclassified.end()) {
      continue;
    }
    if (cache_hit) {
      window.bytes -= std::min(window.bytes, found->second);
      std::erase_if(window.intervals, [transfer](const Interval& interval) {
        return interval.transfer == transfer;
      });
    }
    window.unclassified.erase(found);
  }
}

std::optional<LinkSample> LinkMeter::Release() {
  std::optional<LinkSample> released;
  while (!closed_.empty() && closed_.front().unclassified.empty()) {
    ClosedWindow window = std::move(closed_.front());
    closed_.pop_front();
    const absl::Duration busy = UnionLength(window.intervals);
    if (window.bytes < min_sample_bytes_ || busy <= absl::ZeroDuration()) {
      CarryForward(std::move(window));
      continue;
    }
    if (released.has_value()) {
      released->bytes = SaturatingAdd(released->bytes, window.bytes);
      released->busy_time += busy;
      released->time_to_first_byte = window.time_to_first_byte;
    } else {
      released = LinkSample{.bytes = window.bytes,
                            .busy_time = busy,
                            .time_to_first_byte = window.time_to_first_byte};
    }
  }
  return released;
}

void LinkMeter::CarryForward(ClosedWindow window) {
  if (!closed_.empty()) {
    ClosedWindow& next = closed_.front();
    next.bytes = SaturatingAdd(next.bytes, window.bytes);
    next.floor = window.floor;
    next.intervals.insert(next.intervals.begin(), window.intervals.begin(),
                          window.intervals.end());
    return;
  }
  window_bytes_ = SaturatingAdd(window_bytes_, window.bytes);
  floor_ = window.floor;
  finished_.insert(finished_.begin(), window.intervals.begin(),
                   window.intervals.end());
}

}
