#ifndef PENUMBRA_PROTOCOL_RTSP_MESSAGE_H_
#define PENUMBRA_PROTOCOL_RTSP_MESSAGE_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace penumbra::protocol {

inline constexpr std::size_t kMaxRtspHeaderBytes = 16'384;
inline constexpr std::size_t kMaxRtspHeaders = 64;
inline constexpr std::size_t kMaxRtspBodyBytes = 1'048'576;
inline constexpr std::size_t kMaxRtspBufferedBytes =
    kMaxRtspHeaderBytes + kMaxRtspBodyBytes + 65539;

using RtspHeaders = std::vector<std::pair<std::string, std::string>>;

struct RtspResponse {
  int status = 0;
  std::string reason;
  RtspHeaders headers;
  std::string body;

  [[nodiscard]] std::optional<std::string_view> Header(
      std::string_view name) const;
  [[nodiscard]] std::vector<std::string_view> HeaderValues(
      std::string_view name) const;
};

struct RtspServerRequest {
  std::string method;
  std::string uri;
  RtspHeaders headers;
  std::string body;

  [[nodiscard]] std::optional<std::string_view> Header(
      std::string_view name) const;
};

struct RtspInterleavedFrame {
  uint8_t channel = 0;
  std::vector<uint8_t> payload;
};

using RtspEvent =
    std::variant<RtspResponse, RtspServerRequest, RtspInterleavedFrame>;

class RtspStreamParser {
 public:
  void Feed(std::span<const uint8_t> bytes);

  [[nodiscard]] std::optional<RtspEvent> Next();

  [[nodiscard]] bool Failed() const { return failed_; }

  [[nodiscard]] std::size_t BufferedBytes() const { return buffer_.size(); }

 private:
  std::deque<uint8_t> buffer_;
  bool failed_ = false;
};

struct RtspRequest {
  std::string method;
  std::string uri;
  uint32_t cseq = 0;
  RtspHeaders headers;
  std::string body;
};

[[nodiscard]] std::string FormatRtspRequest(const RtspRequest& request);

[[nodiscard]] std::string FormatRtspResponse(int status,
                                             std::string_view reason,
                                             uint32_t cseq);

[[nodiscard]] std::vector<uint8_t> FrameInterleaved(
    uint8_t channel, std::span<const uint8_t> payload);

}

#endif
