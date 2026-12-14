#include "penumbra/protocol/jitter_buffer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

namespace penumbra::protocol {

JitterBuffer::JitterBuffer(JitterBufferConfig config) : config_(config) {
  config_.max_packets = std::max<std::size_t>(config_.max_packets, 1);
  config_.reorder_window_us = std::max<int64_t>(config_.reorder_window_us, 0);
  config_.resynchronise_distance =
      std::max<int64_t>(config_.resynchronise_distance, 1);
}

JitterPushResult JitterBuffer::Push(JitterPacket packet) {
  ++stats_.received;
  if (!started_) {
    started_ = true;
    highest_ = packet.sequence;
    next_expected_ = highest_;
    packets_.emplace(highest_, std::move(packet));
    stats_.max_depth = 1;
    return JitterPushResult::kQueued;
  }
  const auto delta = static_cast<int16_t>(
      static_cast<uint16_t>(packet.sequence - static_cast<uint16_t>(highest_)));
  const int64_t distance = delta < 0 ? -static_cast<int64_t>(delta) : delta;
  if (distance > config_.resynchronise_distance) {
    DrainBufferedInto(ready_);
    ++stats_.resynchronisations;
    highest_ = packet.sequence;
    next_expected_ = highest_;
    discontinuity_pending_ = true;
    packets_.emplace(highest_, std::move(packet));
    return JitterPushResult::kResynchronised;
  }
  const int64_t extended = highest_ + delta;
  if (extended < next_expected_) {
    ++stats_.late;
    return JitterPushResult::kLate;
  }
  if (packets_.contains(extended)) {
    ++stats_.duplicates;
    return JitterPushResult::kDuplicate;
  }
  if (extended < highest_) {
    ++stats_.reordered;
  } else {
    highest_ = extended;
  }
  packets_.emplace(extended, std::move(packet));
  stats_.max_depth = std::max(stats_.max_depth, packets_.size());
  return JitterPushResult::kQueued;
}

void JitterBuffer::DrainBufferedInto(std::vector<JitterRelease>& out) {
  int64_t expected = next_expected_;
  for (auto& [extended, packet] : packets_) {
    JitterRelease release;
    release.lost_before = static_cast<uint32_t>(extended - expected);
    release.discontinuity = release.lost_before > 0 || discontinuity_pending_;
    discontinuity_pending_ = false;
    stats_.lost += release.lost_before;
    release.packet = std::move(packet);
    out.push_back(std::move(release));
    ++stats_.released;
    expected = extended + 1;
  }
  packets_.clear();
}

std::vector<JitterRelease> JitterBuffer::Release(int64_t now_us) {
  std::vector<JitterRelease> out;
  out.swap(ready_);
  while (!packets_.empty()) {
    auto head = packets_.begin();
    JitterRelease release;
    if (head->first == next_expected_) {
      release.discontinuity = discontinuity_pending_;
    } else if (const bool expired = now_us - head->second.arrival_us >=
                                    config_.reorder_window_us;
               expired || packets_.size() > config_.max_packets) {
      if (!expired) {
        ++stats_.overflow_releases;
      }
      release.lost_before = static_cast<uint32_t>(head->first - next_expected_);
      release.discontinuity = true;
      stats_.lost += release.lost_before;
    } else {
      break;
    }
    discontinuity_pending_ = false;
    next_expected_ = head->first + 1;
    release.packet = std::move(head->second);
    packets_.erase(head);
    out.push_back(std::move(release));
    ++stats_.released;
  }
  return out;
}

std::vector<JitterRelease> JitterBuffer::Flush() {
  std::vector<JitterRelease> out;
  out.swap(ready_);
  const int64_t last =
      packets_.empty() ? next_expected_ : std::prev(packets_.end())->first + 1;
  DrainBufferedInto(out);
  next_expected_ = last;
  return out;
}

void JitterBuffer::Reset() {
  packets_.clear();
  ready_.clear();
  next_expected_ = 0;
  highest_ = 0;
  started_ = false;
  discontinuity_pending_ = false;
  stats_ = JitterBufferStats();
}

std::optional<int64_t> JitterBuffer::NextDeadlineUs() const {
  if (!ready_.empty()) {
    return std::nullopt;
  }
  if (packets_.empty()) {
    return std::nullopt;
  }
  const auto head = packets_.begin();
  if (head->first == next_expected_) {
    return std::nullopt;
  }
  return head->second.arrival_us + config_.reorder_window_us;
}

std::size_t JitterBuffer::Depth() const {
  return packets_.size() + ready_.size();
}

const JitterBufferStats& JitterBuffer::Stats() const { return stats_; }

}
