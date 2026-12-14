#include "penumbra/protocol/rtcp_receiver_report.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::protocol {
namespace {

constexpr uint32_t kSequenceModulus = 1U << 16;
constexpr uint32_t kMaxDropout = 3000;
constexpr uint32_t kMaxMisorder = 100;
constexpr uint32_t kMinSequential = 2;
constexpr int64_t kMicrosPerSecond = 1000000;
constexpr int64_t kMaxCumulativeLost = 0x7FFFFF;
constexpr int64_t kMinCumulativeLost = -0x800000;
constexpr uint8_t kRtpVersionBits = 0x80;
constexpr uint8_t kReceiverReportType = 201;
constexpr uint8_t kSourceDescriptionType = 202;
constexpr uint8_t kCnameItem = 1;
constexpr double kSenderShare = 0.25;
constexpr double kReceiverShare = 0.75;
constexpr double kRtcpShare = 0.05;
constexpr double kMinIntervalSeconds = 5.0;
constexpr double kInitialMinIntervalSeconds = 2.5;
constexpr double kCompensation = 1.21828;
constexpr double kBitsPerByte = 8.0;

void PutU16(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

void PutU32(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value >> 24));
  out.push_back(static_cast<uint8_t>(value >> 16));
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

uint32_t RtpUnits(int64_t micros, uint32_t clock_rate_hz) {
  const int64_t seconds = micros / kMicrosPerSecond;
  const int64_t remainder = micros % kMicrosPerSecond;
  const int64_t units = (seconds * clock_rate_hz) +
                        ((remainder * clock_rate_hz) / kMicrosPerSecond);
  return static_cast<uint32_t>(units);
}

}

RtpReceptionStatistics::RtpReceptionStatistics(uint32_t clock_rate_hz)
    : clock_rate_hz_(clock_rate_hz) {}

void RtpReceptionStatistics::Restart(uint32_t ssrc, uint16_t sequence) {
  ssrc_ = ssrc;
  InitSequence(sequence);
  max_sequence_ = static_cast<uint16_t>(sequence - 1);
  probation_ = kMinSequential;
  received_ = 0;
  has_transit_ = false;
  jitter_ = 0;
  last_sender_report_.reset();
}

void RtpReceptionStatistics::InitSequence(uint16_t sequence) {
  base_sequence_ = sequence;
  max_sequence_ = sequence;
  bad_sequence_ = kSequenceModulus + 1;
  cycles_ = 0;
  received_ = 0;
  received_prior_ = 0;
  expected_prior_ = 0;
}

bool RtpReceptionStatistics::UpdateSequence(uint16_t sequence) {
  const auto delta = static_cast<uint16_t>(sequence - max_sequence_);
  if (probation_ > 0) {
    if (sequence == static_cast<uint16_t>(max_sequence_ + 1)) {
      --probation_;
      max_sequence_ = sequence;
      if (probation_ == 0) {
        InitSequence(sequence);
        ++received_;
        return true;
      }
    } else {
      probation_ = kMinSequential - 1;
      max_sequence_ = sequence;
    }
    return false;
  }
  if (delta < kMaxDropout) {
    if (sequence < max_sequence_) {
      cycles_ += kSequenceModulus;
    }
    max_sequence_ = sequence;
  } else if (delta <= kSequenceModulus - kMaxMisorder) {
    if (sequence == bad_sequence_) {
      InitSequence(sequence);
    } else {
      bad_sequence_ = (sequence + 1U) & (kSequenceModulus - 1);
      return false;
    }
  }
  ++received_;
  return true;
}

void RtpReceptionStatistics::UpdateJitter(uint32_t rtp_timestamp,
                                          int64_t arrival_us) {
  const auto transit = static_cast<int32_t>(
      RtpUnits(arrival_us, clock_rate_hz_) - rtp_timestamp);
  if (has_transit_) {
    const int64_t difference =
        std::abs(static_cast<int64_t>(transit) - transit_);
    jitter_ += (static_cast<double>(difference) - jitter_) / 16.0;
  }
  transit_ = transit;
  has_transit_ = true;
}

bool RtpReceptionStatistics::OnPacket(uint32_t ssrc, uint16_t sequence,
                                      uint32_t rtp_timestamp,
                                      int64_t arrival_us) {
  if (!ssrc_.has_value() || *ssrc_ != ssrc) {
    Restart(ssrc, sequence);
  }
  const bool counted = UpdateSequence(sequence);
  if (counted) {
    UpdateJitter(rtp_timestamp, arrival_us);
  }
  return counted;
}

void RtpReceptionStatistics::OnSenderReport(const RtcpSenderReport& report,
                                            int64_t arrival_us) {
  if (ssrc_.has_value() && *ssrc_ != report.ssrc) {
    return;
  }
  last_sender_report_ =
      (report.ntp_seconds << 16) | (report.ntp_fraction >> 16);
  last_sender_report_arrival_us_ = arrival_us;
}

std::optional<RtcpReportBlock> RtpReceptionStatistics::MakeReportBlock(
    int64_t now_us) {
  if (!ssrc_.has_value() || probation_ > 0) {
    return std::nullopt;
  }
  const uint64_t extended_max = static_cast<uint64_t>(cycles_) + max_sequence_;
  const uint64_t expected = extended_max - base_sequence_ + 1;
  const int64_t lost =
      static_cast<int64_t>(expected) - static_cast<int64_t>(received_);
  const uint64_t expected_interval = expected - expected_prior_;
  const uint64_t received_interval = received_ - received_prior_;
  const int64_t lost_interval = static_cast<int64_t>(expected_interval) -
                                static_cast<int64_t>(received_interval);
  expected_prior_ = expected;
  received_prior_ = received_;

  RtcpReportBlock block;
  block.ssrc = *ssrc_;
  if (expected_interval > 0 && lost_interval > 0) {
    block.fraction_lost = static_cast<uint8_t>(
        (static_cast<uint64_t>(lost_interval) << 8) / expected_interval);
  }
  block.cumulative_lost = static_cast<int32_t>(
      std::clamp(lost, kMinCumulativeLost, kMaxCumulativeLost));
  block.extended_highest_sequence = static_cast<uint32_t>(extended_max);
  block.jitter = static_cast<uint32_t>(jitter_);
  if (last_sender_report_.has_value()) {
    block.last_sender_report = *last_sender_report_;
    const int64_t delay_us =
        std::max<int64_t>(0, now_us - last_sender_report_arrival_us_);
    block.delay_since_last_sender_report =
        static_cast<uint32_t>((delay_us * 65536) / kMicrosPerSecond);
  }
  return block;
}

std::vector<uint8_t> SerialiseReceiverReport(
    uint32_t reporter_ssrc, std::span<const RtcpReportBlock> blocks,
    std::string_view cname) {
  const std::span<const RtcpReportBlock> sent =
      blocks.first(std::min(blocks.size(), kMaxRtcpReportBlocks));
  std::vector<uint8_t> out;
  out.push_back(static_cast<uint8_t>(kRtpVersionBits | sent.size()));
  out.push_back(kReceiverReportType);
  PutU16(out, static_cast<uint32_t>(1 + (6 * sent.size())));
  PutU32(out, reporter_ssrc);
  for (const RtcpReportBlock& block : sent) {
    PutU32(out, block.ssrc);
    out.push_back(block.fraction_lost);
    const auto lost = static_cast<uint32_t>(block.cumulative_lost);
    out.push_back(static_cast<uint8_t>(lost >> 16));
    out.push_back(static_cast<uint8_t>(lost >> 8));
    out.push_back(static_cast<uint8_t>(lost));
    PutU32(out, block.extended_highest_sequence);
    PutU32(out, block.jitter);
    PutU32(out, block.last_sender_report);
    PutU32(out, block.delay_since_last_sender_report);
  }

  const std::string_view text = cname.substr(0, kMaxRtcpCnameSize);
  const std::size_t chunk = 4 + 2 + text.size();
  const std::size_t padded = (chunk / 4 + 1) * 4;
  const std::size_t sdes_start = out.size();
  out.push_back(kRtpVersionBits | 1U);
  out.push_back(kSourceDescriptionType);
  PutU16(out, static_cast<uint32_t>(padded / 4));
  PutU32(out, reporter_ssrc);
  out.push_back(kCnameItem);
  out.push_back(static_cast<uint8_t>(text.size()));
  out.insert(out.end(), text.begin(), text.end());
  out.resize(sdes_start + 4 + padded, 0);
  return out;
}

int64_t RtcpReceiverIntervalUs(const RtcpIntervalInputs& inputs,
                               double random_unit) {
  const double minimum =
      inputs.initial ? kInitialMinIntervalSeconds : kMinIntervalSeconds;
  double interval = minimum;
  const double rtcp_bytes_per_second =
      inputs.session_bandwidth_bps / kBitsPerByte * kRtcpShare;
  if (rtcp_bytes_per_second > 0 && inputs.average_packet_size_bytes > 0) {
    const auto members =
        static_cast<double>(std::max<std::size_t>(inputs.members, 1));
    const auto senders = static_cast<double>(inputs.senders);
    double bandwidth = rtcp_bytes_per_second;
    double sharing = members;
    if (senders <= members * kSenderShare) {
      bandwidth *= kReceiverShare;
      sharing = std::max(members - senders, 1.0);
    }
    interval = std::max(minimum,
                        inputs.average_packet_size_bytes * sharing / bandwidth);
  }
  const double unit = std::clamp(random_unit, 0.0, 1.0);
  const double randomised = interval * (0.5 + unit) / kCompensation;
  return static_cast<int64_t>(std::llround(randomised * kMicrosPerSecond));
}

}
