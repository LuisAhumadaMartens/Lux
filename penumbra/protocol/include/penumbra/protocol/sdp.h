#ifndef PENUMBRA_PROTOCOL_SDP_H_
#define PENUMBRA_PROTOCOL_SDP_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace penumbra::protocol {

inline constexpr std::size_t kMaxSdpBytes = 65'536;
inline constexpr std::size_t kMaxSdpMedia = 16;
inline constexpr std::size_t kMaxSdpAttributes = 256;

struct SdpRtpMap {
  uint8_t payload_type = 0;
  std::string encoding;
  uint32_t clock_rate = 0;
  uint32_t channels = 0;
};

struct SdpMedia {
  std::string type;
  uint16_t port = 0;
  std::string protocol;
  std::vector<uint8_t> payload_types;
  std::string control;
  std::string connection_address;
  std::vector<SdpRtpMap> rtpmaps;
  std::vector<std::pair<uint8_t, std::string>> fmtp;
  bool recv_only = false;
};

struct SdpSession {
  std::string name;
  std::string control;
  std::string connection_address;
  std::optional<double> range_start_seconds;
  std::optional<double> range_end_seconds;
  std::vector<SdpMedia> media;
};

[[nodiscard]] std::optional<SdpSession> ParseSdp(std::string_view text);

[[nodiscard]] std::optional<SdpRtpMap> FindRtpMap(const SdpMedia& media,
                                                  uint8_t payload_type);

[[nodiscard]] std::optional<std::string_view> FindFmtp(const SdpMedia& media,
                                                       uint8_t payload_type);

using FmtpParameters = std::vector<std::pair<std::string, std::string>>;

[[nodiscard]] FmtpParameters ParseFmtpParameters(std::string_view fmtp);

[[nodiscard]] std::optional<std::string_view> FindFmtpParameter(
    const FmtpParameters& parameters, std::string_view name);

[[nodiscard]] std::string ResolveControlUrl(std::string_view base,
                                            std::string_view control);

[[nodiscard]] std::optional<uint32_t> ParseDecimal(std::string_view text);

[[nodiscard]] std::string LowerAscii(std::string_view text);

[[nodiscard]] bool EqualsIgnoreAsciiCase(std::string_view left,
                                         std::string_view right);

[[nodiscard]] std::string_view TrimAscii(std::string_view text);

[[nodiscard]] std::optional<std::vector<uint8_t>> DecodeBase64(
    std::string_view text);

[[nodiscard]] std::optional<std::vector<uint8_t>> DecodeHex(
    std::string_view text);

}

#endif
