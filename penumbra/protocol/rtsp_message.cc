#include "penumbra/protocol/rtsp_message.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/protocol/sdp.h"

namespace penumbra::protocol {
namespace {

constexpr uint8_t kInterleavedMagic = '$';
constexpr std::size_t kInterleavedHeaderSize = 4;
constexpr std::string_view kVersion = "RTSP/1.0";

std::optional<std::string_view> FindHeader(const RtspHeaders& headers,
                                           std::string_view name) {
  for (const auto& [key, value] : headers) {
    if (EqualsIgnoreAsciiCase(key, name)) {
      return std::string_view(value);
    }
  }
  return std::nullopt;
}

std::optional<std::size_t> FindHeaderEnd(const std::deque<uint8_t>& buffer) {
  const std::size_t limit = std::min(buffer.size(), kMaxRtspHeaderBytes);
  for (std::size_t i = 3; i < limit; ++i) {
    if (buffer[i - 3] == '\r' && buffer[i - 2] == '\n' &&
        buffer[i - 1] == '\r' && buffer[i] == '\n') {
      return i + 1;
    }
  }
  return std::nullopt;
}

bool ParseHeaders(std::string_view block, RtspHeaders& headers) {
  std::size_t start = 0;
  while (start < block.size()) {
    std::size_t end = block.find("\r\n", start);
    if (end == std::string_view::npos) {
      end = block.size();
    }
    const std::string_view line = block.substr(start, end - start);
    start = end + 2;
    if (line.empty()) {
      continue;
    }
    if (line.front() == ' ' || line.front() == '\t') {
      if (headers.empty()) {
        return false;
      }
      headers.back().second.push_back(' ');
      headers.back().second.append(TrimAscii(line));
      continue;
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0) {
      return false;
    }
    if (headers.size() >= kMaxRtspHeaders) {
      return false;
    }
    headers.emplace_back(std::string(TrimAscii(line.substr(0, colon))),
                         std::string(TrimAscii(line.substr(colon + 1))));
  }
  return true;
}

std::optional<std::size_t> ContentLength(const RtspHeaders& headers) {
  const std::optional<std::string_view> value =
      FindHeader(headers, "Content-Length");
  if (!value.has_value()) {
    return std::size_t{0};
  }
  const std::optional<uint32_t> length = ParseDecimal(*value);
  if (!length.has_value() || *length > kMaxRtspBodyBytes) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(*length);
}

}

std::optional<std::string_view> RtspResponse::Header(
    std::string_view name) const {
  return FindHeader(headers, name);
}

std::vector<std::string_view> RtspResponse::HeaderValues(
    std::string_view name) const {
  std::vector<std::string_view> values;
  for (const auto& [key, value] : headers) {
    if (EqualsIgnoreAsciiCase(key, name)) {
      values.emplace_back(value);
    }
  }
  return values;
}

std::optional<std::string_view> RtspServerRequest::Header(
    std::string_view name) const {
  return FindHeader(headers, name);
}

void RtspStreamParser::Feed(std::span<const uint8_t> bytes) {
  if (failed_) {
    return;
  }
  if (buffer_.size() + bytes.size() > kMaxRtspBufferedBytes) {
    failed_ = true;
    buffer_.clear();
    return;
  }
  buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

std::optional<RtspEvent> RtspStreamParser::Next() {
  while (!buffer_.empty() &&
         (buffer_.front() == '\r' || buffer_.front() == '\n')) {
    buffer_.pop_front();
  }
  if (failed_ || buffer_.empty()) {
    return std::nullopt;
  }
  if (buffer_.front() == kInterleavedMagic) {
    if (buffer_.size() < kInterleavedHeaderSize) {
      return std::nullopt;
    }
    const std::size_t length =
        (static_cast<std::size_t>(buffer_[2]) << 8) | buffer_[3];
    if (buffer_.size() < kInterleavedHeaderSize + length) {
      return std::nullopt;
    }
    RtspInterleavedFrame frame;
    frame.channel = buffer_[1];
    frame.payload.assign(
        buffer_.begin() + static_cast<std::ptrdiff_t>(kInterleavedHeaderSize),
        buffer_.begin() +
            static_cast<std::ptrdiff_t>(kInterleavedHeaderSize + length));
    buffer_.erase(buffer_.begin(),
                  buffer_.begin() + static_cast<std::ptrdiff_t>(
                                        kInterleavedHeaderSize + length));
    return RtspEvent(std::move(frame));
  }
  const std::optional<std::size_t> header_end = FindHeaderEnd(buffer_);
  if (!header_end.has_value()) {
    if (buffer_.size() >= kMaxRtspHeaderBytes) {
      failed_ = true;
      buffer_.clear();
    }
    return std::nullopt;
  }
  const std::string head(
      buffer_.begin(),
      buffer_.begin() + static_cast<std::ptrdiff_t>(*header_end));
  const std::size_t line_end = head.find("\r\n");
  const std::string_view start_line =
      std::string_view(head).substr(0, line_end);
  RtspHeaders headers;
  if (!ParseHeaders(std::string_view(head).substr(line_end + 2), headers)) {
    failed_ = true;
    buffer_.clear();
    return std::nullopt;
  }
  const std::optional<std::size_t> body_length = ContentLength(headers);
  if (!body_length.has_value()) {
    failed_ = true;
    buffer_.clear();
    return std::nullopt;
  }
  if (buffer_.size() < *header_end + *body_length) {
    return std::nullopt;
  }
  std::string body(buffer_.begin() + static_cast<std::ptrdiff_t>(*header_end),
                   buffer_.begin() +
                       static_cast<std::ptrdiff_t>(*header_end + *body_length));
  buffer_.erase(buffer_.begin(),
                buffer_.begin() +
                    static_cast<std::ptrdiff_t>(*header_end + *body_length));
  const std::size_t first_space = start_line.find(' ');
  if (first_space == std::string_view::npos) {
    failed_ = true;
    buffer_.clear();
    return std::nullopt;
  }
  if (start_line.substr(0, first_space) == kVersion) {
    const std::string_view rest = start_line.substr(first_space + 1);
    const std::size_t second_space = rest.find(' ');
    const std::string_view code = rest.substr(0, second_space);
    const std::optional<uint32_t> parsed = ParseDecimal(code);
    if (code.size() != 3 || !parsed.has_value()) {
      failed_ = true;
      buffer_.clear();
      return std::nullopt;
    }
    const int status = static_cast<int>(*parsed);
    RtspResponse response;
    response.status = status;
    if (second_space != std::string_view::npos) {
      response.reason = std::string(rest.substr(second_space + 1));
    }
    response.headers = std::move(headers);
    response.body = std::move(body);
    return RtspEvent(std::move(response));
  }
  const std::size_t second_space = start_line.find(' ', first_space + 1);
  if (second_space == std::string_view::npos ||
      start_line.substr(second_space + 1) != kVersion) {
    failed_ = true;
    buffer_.clear();
    return std::nullopt;
  }
  RtspServerRequest request;
  request.method = std::string(start_line.substr(0, first_space));
  request.uri = std::string(
      start_line.substr(first_space + 1, second_space - first_space - 1));
  request.headers = std::move(headers);
  request.body = std::move(body);
  return RtspEvent(std::move(request));
}

std::string FormatRtspRequest(const RtspRequest& request) {
  std::string text = request.method + " " + request.uri + " " +
                     std::string(kVersion) +
                     "\r\nCSeq: " + std::to_string(request.cseq) + "\r\n";
  for (const auto& [name, value] : request.headers) {
    text.append(name).append(": ").append(value).append("\r\n");
  }
  if (!request.body.empty()) {
    text += "Content-Length: " + std::to_string(request.body.size()) + "\r\n";
  }
  text += "\r\n";
  text += request.body;
  return text;
}

std::string FormatRtspResponse(int status, std::string_view reason,
                               uint32_t cseq) {
  return std::string(kVersion) + " " + std::to_string(status) + " " +
         std::string(reason) + "\r\nCSeq: " + std::to_string(cseq) + "\r\n\r\n";
}

std::vector<uint8_t> FrameInterleaved(uint8_t channel,
                                      std::span<const uint8_t> payload) {
  std::vector<uint8_t> frame;
  if (payload.size() > 0xFFFF) {
    return frame;
  }
  frame.reserve(payload.size() + kInterleavedHeaderSize);
  frame.push_back(kInterleavedMagic);
  frame.push_back(channel);
  frame.push_back(static_cast<uint8_t>(payload.size() >> 8));
  frame.push_back(static_cast<uint8_t>(payload.size()));
  frame.insert(frame.end(), payload.begin(), payload.end());
  return frame;
}

}
