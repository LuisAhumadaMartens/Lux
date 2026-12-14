#include "penumbra/protocol/rtp_depacketiser.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/protocol/rtp_packet.h"
#include "penumbra/protocol/sdp.h"

namespace penumbra::protocol {
namespace {

constexpr std::size_t kTransportPacketSize = 188;
constexpr uint8_t kH264Aggregate = 24;
constexpr uint8_t kH264Fu = 28;
constexpr uint8_t kH264Idr = 5;
constexpr uint8_t kH265Ap = 48;
constexpr uint8_t kH265Fu = 49;
constexpr uint8_t kH265FirstKey = 16;
constexpr uint8_t kH265LastKey = 21;
constexpr std::size_t kMaxParameterSets = 16;

class NalDepacketiser : public RtpDepacketiser {
 public:
  void Push(const RtpPacketView& packet, uint32_t lost_before) final {
    ++stats_.packets;
    if (pending_.has_value() && packet.timestamp != pending_->rtp_timestamp) {
      FinishUnit();
    }
    if (lost_before > 0) {
      fragment_active_ = false;
      fragment_.clear();
      if (pending_.has_value()) {
        pending_->damaged = true;
        pending_->discontinuity = true;
      } else {
        discontinuity_ = true;
      }
    }
    if (!pending_.has_value()) {
      pending_ = DepacketisedUnit();
      pending_->rtp_timestamp = packet.timestamp;
      pending_->discontinuity = discontinuity_;
      discontinuity_ = false;
    }
    if (packet.payload.empty() || !Handle(packet.payload)) {
      ++stats_.unsupported_packets;
    }
    if (packet.marker) {
      FinishUnit();
    }
  }

  void Flush() final {
    fragment_active_ = false;
    fragment_.clear();
    FinishUnit();
  }

 protected:
  virtual bool Handle(std::span<const uint8_t> payload) = 0;
  [[nodiscard]] virtual bool IsKeyNal(
      const std::vector<uint8_t>& nal) const = 0;

  void AddNal(std::vector<uint8_t> nal) {
    if (nal.empty() || !pending_.has_value()) {
      return;
    }
    if (IsKeyNal(nal)) {
      pending_->key_frame = true;
    }
    pending_unit_bytes_ += nal.size();
    if (pending_unit_bytes_ > kMaxDepacketisedUnitBytes) {
      pending_->damaged = true;
      return;
    }
    pending_->parts.push_back(std::move(nal));
  }

  void DropFragment() {
    if (fragment_active_ && pending_.has_value()) {
      pending_->damaged = true;
    }
    fragment_active_ = false;
    fragment_.clear();
    ++stats_.dropped_packets;
  }

  bool fragment_active_ = false;
  std::vector<uint8_t> fragment_;

 private:
  void FinishUnit() {
    if (!pending_.has_value()) {
      return;
    }
    DepacketisedUnit unit = std::move(*pending_);
    pending_.reset();
    pending_unit_bytes_ = 0;
    if (unit.parts.empty()) {
      if (unit.damaged || unit.discontinuity) {
        discontinuity_ = true;
      }
      return;
    }
    if (unit.damaged) {
      ++stats_.damaged_units;
    }
    Emit(std::move(unit));
  }

  std::optional<DepacketisedUnit> pending_;
  std::size_t pending_unit_bytes_ = 0;
  bool discontinuity_ = false;
};

class H264Depacketiser final : public NalDepacketiser {
 protected:
  bool Handle(std::span<const uint8_t> payload) override {
    const uint8_t type = payload[0] & 0x1F;
    if (type >= 1 && type < kH264Aggregate) {
      AddNal(std::vector<uint8_t>(payload.begin(), payload.end()));
      return true;
    }
    if (type == kH264Aggregate) {
      return HandleAggregate(payload.subspan(1));
    }
    if (type == kH264Fu) {
      return HandleFragment(payload);
    }
    return false;
  }

  [[nodiscard]] bool IsKeyNal(const std::vector<uint8_t>& nal) const override {
    return (nal[0] & 0x1F) == kH264Idr;
  }

 private:
  bool HandleAggregate(std::span<const uint8_t> body) {
    std::size_t offset = 0;
    bool any = false;
    while (offset + 2 <= body.size()) {
      const std::size_t size =
          (static_cast<std::size_t>(body[offset]) << 8) | body[offset + 1];
      offset += 2;
      if (size == 0 || offset + size > body.size()) {
        return any;
      }
      AddNal(std::vector<uint8_t>(
          body.begin() + static_cast<std::ptrdiff_t>(offset),
          body.begin() + static_cast<std::ptrdiff_t>(offset + size)));
      any = true;
      offset += size;
    }
    return any;
  }

  bool HandleFragment(std::span<const uint8_t> payload) {
    if (payload.size() < 3) {
      return false;
    }
    const uint8_t indicator = payload[0];
    const uint8_t header = payload[1];
    const bool start = (header & 0x80) != 0;
    const bool end = (header & 0x40) != 0;
    if (start) {
      fragment_.clear();
      fragment_.push_back(
          static_cast<uint8_t>((indicator & 0xE0) | (header & 0x1F)));
      fragment_active_ = true;
    } else if (!fragment_active_) {
      DropFragment();
      return true;
    }
    fragment_.insert(fragment_.end(), payload.begin() + 2, payload.end());
    if (fragment_.size() > kMaxDepacketisedUnitBytes) {
      DropFragment();
      return true;
    }
    if (end) {
      fragment_active_ = false;
      AddNal(std::move(fragment_));
      fragment_.clear();
    }
    return true;
  }
};

class H265Depacketiser final : public NalDepacketiser {
 protected:
  bool Handle(std::span<const uint8_t> payload) override {
    if (payload.size() < 3) {
      return false;
    }
    const uint8_t type = (payload[0] >> 1) & 0x3F;
    if (type < kH265Ap) {
      AddNal(std::vector<uint8_t>(payload.begin(), payload.end()));
      return true;
    }
    if (type == kH265Ap) {
      return HandleAggregate(payload.subspan(2));
    }
    if (type == kH265Fu) {
      return HandleFragment(payload);
    }
    return false;
  }

  [[nodiscard]] bool IsKeyNal(const std::vector<uint8_t>& nal) const override {
    const uint8_t type = (nal[0] >> 1) & 0x3F;
    return type >= kH265FirstKey && type <= kH265LastKey;
  }

 private:
  bool HandleAggregate(std::span<const uint8_t> body) {
    std::size_t offset = 0;
    bool any = false;
    while (offset + 2 <= body.size()) {
      const std::size_t size =
          (static_cast<std::size_t>(body[offset]) << 8) | body[offset + 1];
      offset += 2;
      if (size < 2 || offset + size > body.size()) {
        return any;
      }
      AddNal(std::vector<uint8_t>(
          body.begin() + static_cast<std::ptrdiff_t>(offset),
          body.begin() + static_cast<std::ptrdiff_t>(offset + size)));
      any = true;
      offset += size;
    }
    return any;
  }

  bool HandleFragment(std::span<const uint8_t> payload) {
    if (payload.size() < 4) {
      return false;
    }
    const uint8_t header = payload[2];
    const bool start = (header & 0x80) != 0;
    const bool end = (header & 0x40) != 0;
    if (start) {
      fragment_.clear();
      fragment_.push_back(
          static_cast<uint8_t>((payload[0] & 0x81) | ((header & 0x3F) << 1)));
      fragment_.push_back(payload[1]);
      fragment_active_ = true;
    } else if (!fragment_active_) {
      DropFragment();
      return true;
    }
    fragment_.insert(fragment_.end(), payload.begin() + 3, payload.end());
    if (fragment_.size() > kMaxDepacketisedUnitBytes) {
      DropFragment();
      return true;
    }
    if (end) {
      fragment_active_ = false;
      AddNal(std::move(fragment_));
      fragment_.clear();
    }
    return true;
  }
};

class BitReader {
 public:
  explicit BitReader(std::span<const uint8_t> bytes) : bytes_(bytes) {}

  [[nodiscard]] std::size_t remaining() const {
    return (bytes_.size() * 8) - position_;
  }

  std::optional<uint32_t> Read(uint32_t count) {
    if (count > 32 || count > remaining()) {
      return std::nullopt;
    }
    uint32_t value = 0;
    for (uint32_t i = 0; i < count; ++i) {
      const uint8_t byte = bytes_[position_ / 8];
      value = (value << 1) | ((byte >> (7 - position_ % 8)) & 1);
      ++position_;
    }
    return value;
  }

 private:
  std::span<const uint8_t> bytes_;
  std::size_t position_ = 0;
};

class AacDepacketiser final : public RtpDepacketiser {
 public:
  explicit AacDepacketiser(const AacRtpParameters& parameters)
      : parameters_(parameters) {}

  void Push(const RtpPacketView& packet, uint32_t lost_before) override {
    ++stats_.packets;
    if (lost_before > 0) {
      fragment_active_ = false;
      fragment_.clear();
      discontinuity_ = true;
    }
    BitReader reader(packet.payload);
    const std::optional<uint32_t> header_bits = reader.Read(16);
    if (!header_bits.has_value() || *header_bits > reader.remaining()) {
      ++stats_.unsupported_packets;
      return;
    }
    const uint32_t first_bits =
        parameters_.size_length + parameters_.index_length;
    const uint32_t next_bits =
        parameters_.size_length + parameters_.index_delta_length;
    std::vector<uint32_t> sizes;
    uint32_t consumed = 0;
    while (consumed < *header_bits) {
      const uint32_t width = sizes.empty() ? first_bits : next_bits;
      if (width == 0 || consumed + width > *header_bits) {
        break;
      }
      const std::optional<uint32_t> size = reader.Read(parameters_.size_length);
      const std::optional<uint32_t> index =
          reader.Read(sizes.empty() ? parameters_.index_length
                                    : parameters_.index_delta_length);
      if (!size.has_value() || !index.has_value()) {
        break;
      }
      sizes.push_back(*size);
      consumed += width;
    }
    const std::size_t offset =
        2 + ((static_cast<std::size_t>(*header_bits) + 7) / 8);
    if (offset > packet.payload.size() || sizes.empty()) {
      ++stats_.unsupported_packets;
      return;
    }
    const std::span<const uint8_t> data = packet.payload.subspan(offset);
    if (sizes.size() == 1 && sizes[0] > data.size()) {
      Fragment(packet, data, sizes[0]);
      return;
    }
    if (fragment_active_) {
      fragment_active_ = false;
      fragment_.clear();
      ++stats_.dropped_packets;
    }
    std::size_t position = 0;
    for (std::size_t i = 0; i < sizes.size(); ++i) {
      if (sizes[i] == 0 || position + sizes[i] > data.size()) {
        ++stats_.dropped_packets;
        break;
      }
      DepacketisedUnit unit;
      unit.rtp_timestamp = packet.timestamp + (static_cast<uint32_t>(i) *
                                               parameters_.samples_per_frame);
      unit.key_frame = true;
      unit.discontinuity = discontinuity_;
      discontinuity_ = false;
      unit.parts.emplace_back(
          data.begin() + static_cast<std::ptrdiff_t>(position),
          data.begin() + static_cast<std::ptrdiff_t>(position + sizes[i]));
      position += sizes[i];
      Emit(std::move(unit));
    }
  }

  void Flush() override {
    fragment_active_ = false;
    fragment_.clear();
  }

 private:
  void Fragment(const RtpPacketView& packet, std::span<const uint8_t> data,
                uint32_t total_size) {
    if (!fragment_active_ || fragment_timestamp_ != packet.timestamp) {
      if (fragment_active_) {
        ++stats_.dropped_packets;
      }
      fragment_.clear();
      fragment_active_ = true;
      fragment_timestamp_ = packet.timestamp;
      fragment_total_ = total_size;
    }
    fragment_.insert(fragment_.end(), data.begin(), data.end());
    if (fragment_.size() > kMaxDepacketisedUnitBytes ||
        fragment_.size() > fragment_total_) {
      fragment_active_ = false;
      fragment_.clear();
      ++stats_.dropped_packets;
      return;
    }
    if (packet.marker || fragment_.size() == fragment_total_) {
      fragment_active_ = false;
      if (fragment_.size() != fragment_total_) {
        fragment_.clear();
        ++stats_.dropped_packets;
        return;
      }
      DepacketisedUnit unit;
      unit.rtp_timestamp = packet.timestamp;
      unit.key_frame = true;
      unit.discontinuity = discontinuity_;
      discontinuity_ = false;
      unit.parts.push_back(std::move(fragment_));
      fragment_.clear();
      Emit(std::move(unit));
    }
  }

  AacRtpParameters parameters_;
  bool fragment_active_ = false;
  uint32_t fragment_timestamp_ = 0;
  uint32_t fragment_total_ = 0;
  std::vector<uint8_t> fragment_;
  bool discontinuity_ = false;
};

class MpegTsDepacketiser final : public RtpDepacketiser {
 public:
  void Push(const RtpPacketView& packet, uint32_t lost_before) override {
    ++stats_.packets;
    if (lost_before > 0) {
      discontinuity_ = true;
    }
    if (packet.payload.empty() ||
        packet.payload.size() % kTransportPacketSize != 0) {
      ++stats_.unsupported_packets;
      return;
    }
    DepacketisedUnit unit;
    unit.rtp_timestamp = packet.timestamp;
    unit.discontinuity = discontinuity_;
    discontinuity_ = false;
    unit.parts.emplace_back(packet.payload.begin(), packet.payload.end());
    Emit(std::move(unit));
  }

  void Flush() override {}

 private:
  bool discontinuity_ = false;
};

std::vector<std::vector<uint8_t>> DecodeParameterSets(std::string_view list) {
  std::vector<std::vector<uint8_t>> sets;
  std::size_t start = 0;
  while (start <= list.size() && sets.size() < kMaxParameterSets) {
    std::size_t end = list.find(',', start);
    if (end == std::string_view::npos) {
      end = list.size();
    }
    const std::string_view item = TrimAscii(list.substr(start, end - start));
    if (!item.empty()) {
      std::optional<std::vector<uint8_t>> decoded = DecodeBase64(item);
      if (decoded.has_value() && !decoded->empty()) {
        sets.push_back(std::move(*decoded));
      }
    }
    start = end + 1;
  }
  return sets;
}

std::optional<RtpPayloadFormat> DescribeH264(RtpPayloadFormat format,
                                             const FmtpParameters& fmtp) {
  format.codec = PayloadCodec::kH264;
  if (const auto sets = FindFmtpParameter(fmtp, "sprop-parameter-sets")) {
    format.parameter_sets = DecodeParameterSets(*sets);
  }
  if (const auto mode = FindFmtpParameter(fmtp, "packetization-mode")) {
    format.h264_packetisation_mode = ParseDecimal(*mode).value_or(0);
  }
  return format;
}

std::optional<RtpPayloadFormat> DescribeH265(RtpPayloadFormat format,
                                             const FmtpParameters& fmtp) {
  format.codec = PayloadCodec::kH265;
  for (const std::string_view name : {"sprop-vps", "sprop-sps", "sprop-pps"}) {
    if (const auto value = FindFmtpParameter(fmtp, name)) {
      for (auto& set : DecodeParameterSets(*value)) {
        format.parameter_sets.push_back(std::move(set));
      }
    }
  }
  return format;
}

uint32_t NumberParameter(const FmtpParameters& fmtp, std::string_view name,
                         uint32_t fallback) {
  const auto value = FindFmtpParameter(fmtp, name);
  if (!value.has_value()) {
    return fallback;
  }
  return ParseDecimal(*value).value_or(fallback);
}

std::optional<RtpPayloadFormat> DescribeAac(RtpPayloadFormat format,
                                            const FmtpParameters& fmtp) {
  const auto mode = FindFmtpParameter(fmtp, "mode");
  if (!mode.has_value() || !EqualsIgnoreAsciiCase(*mode, "AAC-hbr")) {
    return std::nullopt;
  }
  format.codec = PayloadCodec::kAac;
  format.aac.size_length = NumberParameter(fmtp, "sizelength", 13);
  format.aac.index_length = NumberParameter(fmtp, "indexlength", 3);
  format.aac.index_delta_length =
      NumberParameter(fmtp, "indexdeltalength", format.aac.index_length);
  if (format.aac.size_length == 0 || format.aac.size_length > 16 ||
      format.aac.index_length > 8 || format.aac.index_delta_length > 8) {
    return std::nullopt;
  }
  if (const auto config = FindFmtpParameter(fmtp, "config")) {
    std::optional<std::vector<uint8_t>> bytes = DecodeHex(*config);
    if (!bytes.has_value() || bytes->empty()) {
      return std::nullopt;
    }
    format.audio_config = std::move(*bytes);
  }
  return format;
}

}

std::vector<DepacketisedUnit> RtpDepacketiser::TakeUnits() {
  std::vector<DepacketisedUnit> units;
  units.swap(ready_);
  return units;
}

void RtpDepacketiser::Emit(DepacketisedUnit unit) {
  ++stats_.units;
  ready_.push_back(std::move(unit));
}

std::optional<RtpPayloadFormat> DescribeRtpPayload(const SdpMedia& media,
                                                   uint8_t payload_type) {
  const std::optional<SdpRtpMap> map = FindRtpMap(media, payload_type);
  if (!map.has_value()) {
    return std::nullopt;
  }
  RtpPayloadFormat format;
  format.payload_type = payload_type;
  format.clock_rate = map->clock_rate;
  format.channels = map->channels;
  const std::optional<std::string_view> fmtp_text =
      FindFmtp(media, payload_type);
  const FmtpParameters fmtp = fmtp_text.has_value()
                                  ? ParseFmtpParameters(*fmtp_text)
                                  : FmtpParameters();
  if (EqualsIgnoreAsciiCase(map->encoding, "H264")) {
    return DescribeH264(format, fmtp);
  }
  if (EqualsIgnoreAsciiCase(map->encoding, "H265") ||
      EqualsIgnoreAsciiCase(map->encoding, "HEVC")) {
    return DescribeH265(format, fmtp);
  }
  if (EqualsIgnoreAsciiCase(map->encoding, "MPEG4-GENERIC")) {
    return DescribeAac(format, fmtp);
  }
  if (EqualsIgnoreAsciiCase(map->encoding, "MP2T")) {
    format.codec = PayloadCodec::kMpegTs;
    return format;
  }
  return std::nullopt;
}

std::unique_ptr<RtpDepacketiser> CreateDepacketiser(
    const RtpPayloadFormat& format) {
  switch (format.codec) {
    case PayloadCodec::kH264:
      return std::make_unique<H264Depacketiser>();
    case PayloadCodec::kH265:
      return std::make_unique<H265Depacketiser>();
    case PayloadCodec::kAac:
      return std::make_unique<AacDepacketiser>(format.aac);
    case PayloadCodec::kMpegTs:
      return std::make_unique<MpegTsDepacketiser>();
  }
  return nullptr;
}

}
