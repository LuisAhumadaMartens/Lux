#include "penumbra/protocol/sdp.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace penumbra::protocol {
namespace {

constexpr uint8_t kStaticPcmu = 0;
constexpr uint8_t kStaticPcma = 8;
constexpr uint8_t kStaticMpa = 14;
constexpr uint8_t kStaticMp2t = 33;

std::optional<double> ParseSeconds(std::string_view text) {
  text = TrimAscii(text);
  if (text.empty() || text.size() > 24) {
    return std::nullopt;
  }
  double whole = 0;
  double fraction = 0;
  double scale = 1;
  bool seen_dot = false;
  bool seen_digit = false;
  for (const char c : text) {
    if (c == '.' && !seen_dot) {
      seen_dot = true;
    } else if (c >= '0' && c <= '9') {
      seen_digit = true;
      if (seen_dot) {
        scale /= 10;
        fraction += (c - '0') * scale;
      } else {
        whole = (whole * 10) + (c - '0');
      }
    } else {
      return std::nullopt;
    }
  }
  if (!seen_digit) {
    return std::nullopt;
  }
  return whole + fraction;
}

std::vector<std::string_view> SplitLines(std::string_view text) {
  std::vector<std::string_view> lines;
  std::size_t start = 0;
  while (start < text.size()) {
    std::size_t end = text.find('\n', start);
    if (end == std::string_view::npos) {
      end = text.size();
    }
    std::string_view line = text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    if (!line.empty()) {
      lines.push_back(line);
    }
    start = end + 1;
  }
  return lines;
}

std::vector<std::string_view> SplitSpaces(std::string_view text) {
  std::vector<std::string_view> parts;
  std::size_t start = 0;
  while (start < text.size()) {
    while (start < text.size() && text[start] == ' ') {
      ++start;
    }
    std::size_t end = start;
    while (end < text.size() && text[end] != ' ') {
      ++end;
    }
    if (end > start) {
      parts.push_back(text.substr(start, end - start));
    }
    start = end;
  }
  return parts;
}

std::string ConnectionHost(std::string_view value) {
  const std::vector<std::string_view> parts = SplitSpaces(value);
  if (parts.size() < 3) {
    return {};
  }
  std::string_view address = parts[2];
  const std::size_t slash = address.find('/');
  if (slash != std::string_view::npos) {
    address = address.substr(0, slash);
  }
  return std::string(address);
}

bool ParseMediaLine(std::string_view value, SdpMedia& media) {
  const std::vector<std::string_view> parts = SplitSpaces(value);
  if (parts.size() < 4) {
    return false;
  }
  media.type = LowerAscii(parts[0]);
  std::string_view port = parts[1];
  const std::size_t slash = port.find('/');
  if (slash != std::string_view::npos) {
    port = port.substr(0, slash);
  }
  const std::optional<uint32_t> port_number = ParseDecimal(port);
  if (!port_number.has_value() || *port_number > 65535) {
    return false;
  }
  media.port = static_cast<uint16_t>(*port_number);
  media.protocol = std::string(parts[2]);
  for (std::size_t i = 3; i < parts.size(); ++i) {
    const std::optional<uint32_t> payload_type = ParseDecimal(parts[i]);
    if (!payload_type.has_value() || *payload_type > 127) {
      return false;
    }
    media.payload_types.push_back(static_cast<uint8_t>(*payload_type));
  }
  return true;
}

bool ParseRtpMap(std::string_view value, SdpRtpMap& map) {
  const std::size_t space = value.find(' ');
  if (space == std::string_view::npos) {
    return false;
  }
  const std::optional<uint32_t> payload_type =
      ParseDecimal(value.substr(0, space));
  if (!payload_type.has_value() || *payload_type > 127) {
    return false;
  }
  std::string_view rest = TrimAscii(value.substr(space + 1));
  const std::size_t first_slash = rest.find('/');
  if (first_slash == std::string_view::npos || first_slash == 0) {
    return false;
  }
  map.payload_type = static_cast<uint8_t>(*payload_type);
  map.encoding = std::string(rest.substr(0, first_slash));
  rest.remove_prefix(first_slash + 1);
  const std::size_t second_slash = rest.find('/');
  const std::optional<uint32_t> clock =
      ParseDecimal(rest.substr(0, second_slash));
  if (!clock.has_value() || *clock == 0) {
    return false;
  }
  map.clock_rate = *clock;
  map.channels = 1;
  if (second_slash != std::string_view::npos) {
    const std::optional<uint32_t> channels =
        ParseDecimal(rest.substr(second_slash + 1));
    if (!channels.has_value() || *channels == 0 || *channels > 64) {
      return false;
    }
    map.channels = *channels;
  }
  return true;
}

void ParseRange(std::string_view value, SdpSession& session) {
  if (!value.starts_with("npt=")) {
    return;
  }
  value.remove_prefix(4);
  const std::size_t dash = value.find('-');
  if (dash == std::string_view::npos) {
    return;
  }
  const std::string_view start = value.substr(0, dash);
  const std::string_view end = value.substr(dash + 1);
  if (start != "now") {
    session.range_start_seconds = ParseSeconds(start);
  }
  if (!end.empty()) {
    session.range_end_seconds = ParseSeconds(end);
  }
}

SdpMedia* StartMedia(std::string_view value, SdpSession& session) {
  if (session.media.size() >= kMaxSdpMedia) {
    return nullptr;
  }
  session.media.emplace_back();
  if (!ParseMediaLine(value, session.media.back())) {
    return nullptr;
  }
  return &session.media.back();
}

void ApplyFmtp(std::string_view argument, SdpMedia& media) {
  const std::size_t space = argument.find(' ');
  if (space == std::string_view::npos) {
    return;
  }
  const std::optional<uint32_t> payload_type =
      ParseDecimal(argument.substr(0, space));
  if (payload_type.has_value() && *payload_type <= 127) {
    media.fmtp.emplace_back(static_cast<uint8_t>(*payload_type),
                            std::string(TrimAscii(argument.substr(space + 1))));
  }
}

void ApplyAttribute(std::string_view value, SdpSession& session,
                    SdpMedia* media) {
  const std::size_t colon = value.find(':');
  const std::string_view name = value.substr(0, colon);
  const std::string_view argument = colon == std::string_view::npos
                                        ? std::string_view()
                                        : value.substr(colon + 1);
  if (name == "control") {
    (media != nullptr ? media->control : session.control) =
        std::string(TrimAscii(argument));
  } else if (name == "range") {
    if (!session.range_end_seconds.has_value() &&
        !session.range_start_seconds.has_value()) {
      ParseRange(TrimAscii(argument), session);
    }
  } else if (media == nullptr) {
    return;
  } else if (name == "recvonly") {
    media->recv_only = true;
  } else if (name == "rtpmap") {
    SdpRtpMap map;
    if (ParseRtpMap(argument, map)) {
      media->rtpmaps.push_back(std::move(map));
    }
  } else if (name == "fmtp") {
    ApplyFmtp(argument, *media);
  }
}

}

std::optional<uint32_t> ParseDecimal(std::string_view text) {
  constexpr std::size_t kMaxDigits = 10;
  if (text.empty() || text.size() > kMaxDigits) {
    return std::nullopt;
  }
  uint64_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') {
      return std::nullopt;
    }
    value = (value * 10) + static_cast<uint64_t>(c - '0');
  }
  if (value > UINT32_MAX) {
    return std::nullopt;
  }
  return static_cast<uint32_t>(value);
}

std::string LowerAscii(std::string_view text) {
  std::string lowered(text);
  for (char& c : lowered) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return lowered;
}

bool EqualsIgnoreAsciiCase(std::string_view left, std::string_view right) {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t i = 0; i < left.size(); ++i) {
    char a = left[i];
    char b = right[i];
    if (a >= 'A' && a <= 'Z') {
      a = static_cast<char>(a - 'A' + 'a');
    }
    if (b >= 'A' && b <= 'Z') {
      b = static_cast<char>(b - 'A' + 'a');
    }
    if (a != b) {
      return false;
    }
  }
  return true;
}

std::string_view TrimAscii(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' ||
                           text.back() == '\r' || text.back() == '\n')) {
    text.remove_suffix(1);
  }
  return text;
}

std::optional<SdpSession> ParseSdp(std::string_view text) {
  if (text.empty() || text.size() > kMaxSdpBytes) {
    return std::nullopt;
  }
  const std::vector<std::string_view> lines = SplitLines(text);
  if (lines.empty() || lines.front() != "v=0") {
    return std::nullopt;
  }
  SdpSession session;
  SdpMedia* current = nullptr;
  std::size_t attributes = 0;
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const std::string_view line = lines[i];
    if (line.size() < 2 || line[1] != '=') {
      return std::nullopt;
    }
    const char type = line[0];
    const std::string_view value = line.substr(2);
    if (type == 'm') {
      current = StartMedia(value, session);
      if (current == nullptr) {
        return std::nullopt;
      }
    } else if (type == 's' && current == nullptr) {
      session.name = std::string(value);
    } else if (type == 'c') {
      std::string host = ConnectionHost(value);
      (current != nullptr ? current->connection_address
                          : session.connection_address) = std::move(host);
    } else if (type == 'a') {
      if (++attributes > kMaxSdpAttributes) {
        return std::nullopt;
      }
      ApplyAttribute(value, session, current);
    }
  }
  return session;
}

std::optional<SdpRtpMap> FindRtpMap(const SdpMedia& media,
                                    uint8_t payload_type) {
  for (const SdpRtpMap& map : media.rtpmaps) {
    if (map.payload_type == payload_type) {
      return map;
    }
  }
  SdpRtpMap fallback;
  fallback.payload_type = payload_type;
  fallback.channels = 1;
  switch (payload_type) {
    case kStaticPcmu:
      fallback.encoding = "PCMU";
      fallback.clock_rate = 8000;
      return fallback;
    case kStaticPcma:
      fallback.encoding = "PCMA";
      fallback.clock_rate = 8000;
      return fallback;
    case kStaticMpa:
      fallback.encoding = "MPA";
      fallback.clock_rate = 90000;
      return fallback;
    case kStaticMp2t:
      fallback.encoding = "MP2T";
      fallback.clock_rate = 90000;
      return fallback;
    default:
      return std::nullopt;
  }
}

std::optional<std::string_view> FindFmtp(const SdpMedia& media,
                                         uint8_t payload_type) {
  for (const auto& [type, parameters] : media.fmtp) {
    if (type == payload_type) {
      return std::string_view(parameters);
    }
  }
  return std::nullopt;
}

FmtpParameters ParseFmtpParameters(std::string_view fmtp) {
  FmtpParameters parameters;
  std::size_t start = 0;
  while (start <= fmtp.size()) {
    std::size_t end = fmtp.find(';', start);
    if (end == std::string_view::npos) {
      end = fmtp.size();
    }
    const std::string_view item = TrimAscii(fmtp.substr(start, end - start));
    if (!item.empty()) {
      const std::size_t equals = item.find('=');
      if (equals == std::string_view::npos) {
        parameters.emplace_back(LowerAscii(item), std::string());
      } else {
        parameters.emplace_back(
            LowerAscii(TrimAscii(item.substr(0, equals))),
            std::string(TrimAscii(item.substr(equals + 1))));
      }
    }
    start = end + 1;
  }
  return parameters;
}

std::optional<std::string_view> FindFmtpParameter(
    const FmtpParameters& parameters, std::string_view name) {
  for (const auto& [key, value] : parameters) {
    if (key == name) {
      return std::string_view(value);
    }
  }
  return std::nullopt;
}

std::string ResolveControlUrl(std::string_view base, std::string_view control) {
  if (control.empty() || control == "*") {
    return std::string(base);
  }
  if (control.find("://") != std::string_view::npos) {
    return std::string(control);
  }
  std::string url(base);
  const std::size_t query = url.find('?');
  if (query != std::string::npos) {
    url.resize(query);
  }
  if (!control.empty() && control.front() == '/') {
    const std::size_t scheme = url.find("://");
    const std::size_t path =
        scheme == std::string::npos ? 0 : url.find('/', scheme + 3);
    if (path != std::string::npos) {
      url.resize(path);
    }
    url.append(control);
    return url;
  }
  if (url.empty() || url.back() != '/') {
    url.push_back('/');
  }
  url.append(control);
  return url;
}

std::optional<std::vector<uint8_t>> DecodeBase64(std::string_view text) {
  std::vector<uint8_t> out;
  uint32_t accumulator = 0;
  int bits = 0;
  std::size_t padding = 0;
  for (const char c : text) {
    int value = 0;
    if (c >= 'A' && c <= 'Z') {
      value = c - 'A';
    } else if (c >= 'a' && c <= 'z') {
      value = c - 'a' + 26;
    } else if (c >= '0' && c <= '9') {
      value = c - '0' + 52;
    } else if (c == '+') {
      value = 62;
    } else if (c == '/') {
      value = 63;
    } else if (c == '=') {
      ++padding;
      continue;
    } else {
      return std::nullopt;
    }
    if (padding != 0) {
      return std::nullopt;
    }
    accumulator = (accumulator << 6) | static_cast<uint32_t>(value);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xFF));
    }
  }
  if (padding > 2) {
    return std::nullopt;
  }
  return out;
}

std::optional<std::vector<uint8_t>> DecodeHex(std::string_view text) {
  if (text.size() % 2 != 0) {
    return std::nullopt;
  }
  std::vector<uint8_t> out;
  out.reserve(text.size() / 2);
  const auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') {
      return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
      return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
      return c - 'A' + 10;
    }
    return -1;
  };
  for (std::size_t i = 0; i < text.size(); i += 2) {
    const int high = nibble(text[i]);
    const int low = nibble(text[i + 1]);
    if (high < 0 || low < 0) {
      return std::nullopt;
    }
    out.push_back(static_cast<uint8_t>((high << 4) | low));
  }
  return out;
}

}
