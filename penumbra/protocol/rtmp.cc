#include "penumbra/protocol/rtmp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/protocol/amf0.h"

namespace penumbra::protocol {
namespace {

constexpr uint8_t kRtmpVersion = 3;
constexpr uint8_t kSetChunkSize = 1;
constexpr uint8_t kAbortMessage = 2;
constexpr uint8_t kAcknowledgement = 3;
constexpr uint8_t kUserControl = 4;
constexpr uint8_t kWindowAckSize = 5;
constexpr uint8_t kSetPeerBandwidth = 6;
constexpr uint8_t kAudioMessage = 8;
constexpr uint8_t kVideoMessage = 9;
constexpr uint8_t kAmf3Data = 15;
constexpr uint8_t kAmf3Command = 17;
constexpr uint8_t kAmf0Data = 18;
constexpr uint8_t kAmf0Command = 20;
constexpr uint8_t kAggregateMessage = 22;
constexpr uint16_t kStreamEof = 1;
constexpr uint16_t kSetBufferLength = 3;
constexpr uint16_t kPingRequest = 6;
constexpr uint16_t kPingResponse = 7;
constexpr uint32_t kControlChunkStream = 2;
constexpr uint32_t kCommandChunkStream = 3;
constexpr uint32_t kPlayChunkStream = 8;
constexpr double kConnectTransaction = 1.0;
constexpr double kCreateStreamTransaction = 2.0;
constexpr uint32_t kExtendedTimestamp = 0xFFFFFF;
constexpr uint32_t kOutgoingChunkSize = 128;
constexpr std::size_t kFlvTagHeaderSize = 11;
constexpr std::size_t kAggregateHeaderSize = 11;

uint32_t ReadU24(std::span<const uint8_t> bytes, std::size_t offset) {
  return (static_cast<uint32_t>(bytes[offset]) << 16) |
         (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
         static_cast<uint32_t>(bytes[offset + 2]);
}

uint32_t ReadU32(std::span<const uint8_t> bytes, std::size_t offset) {
  return (static_cast<uint32_t>(bytes[offset]) << 24) |
         ReadU24(bytes, offset + 1);
}

uint32_t ReadU32Le(std::span<const uint8_t> bytes, std::size_t offset) {
  return static_cast<uint32_t>(bytes[offset]) |
         (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
         (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
         (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

void PutU24(std::vector<uint8_t>& output, uint32_t value) {
  output.push_back(static_cast<uint8_t>(value >> 16));
  output.push_back(static_cast<uint8_t>(value >> 8));
  output.push_back(static_cast<uint8_t>(value));
}

void PutU32(std::vector<uint8_t>& output, uint32_t value) {
  output.push_back(static_cast<uint8_t>(value >> 24));
  PutU24(output, value);
}

void PutU32Le(std::vector<uint8_t>& output, uint32_t value) {
  output.push_back(static_cast<uint8_t>(value));
  output.push_back(static_cast<uint8_t>(value >> 8));
  output.push_back(static_cast<uint8_t>(value >> 16));
  output.push_back(static_cast<uint8_t>(value >> 24));
}

char Lower(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
  return a.size() == b.size() &&
         std::equal(a.begin(), a.end(), b.begin(),
                    [](char x, char y) { return Lower(x) == Lower(y); });
}

std::optional<uint16_t> ParsePort(std::string_view text) {
  if (text.empty() || text.size() > 5) {
    return std::nullopt;
  }
  uint32_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') {
      return std::nullopt;
    }
    value = (value * 10) + static_cast<uint32_t>(c - '0');
  }
  if (value == 0 || value > 65535) {
    return std::nullopt;
  }
  return static_cast<uint16_t>(value);
}

bool IsHostByte(char c) {
  return static_cast<unsigned char>(c) > 0x20 && c != 0x7F;
}

std::vector<uint8_t> CommandPayload(std::string_view name, double transaction,
                                    const std::vector<Amf0Value>& arguments) {
  std::vector<uint8_t> payload;
  WriteAmf0Value(Amf0Value::String(name), payload);
  WriteAmf0Value(Amf0Value::Number(transaction), payload);
  for (const Amf0Value& argument : arguments) {
    WriteAmf0Value(argument, payload);
  }
  return payload;
}

const Amf0Value* InfoObject(const std::vector<Amf0Value>& values) {
  for (std::size_t i = values.size(); i > 2; --i) {
    const Amf0Value& candidate = values[i - 1];
    if (candidate.type == Amf0Value::Type::kObject ||
        candidate.type == Amf0Value::Type::kEcmaArray) {
      return &candidate;
    }
  }
  return nullptr;
}

bool IsEndCode(std::string_view code) {
  return code == "NetStream.Play.Stop" || code == "NetStream.Play.Complete" ||
         code == "NetStream.Play.UnpublishNotify";
}

bool IsFailureCode(std::string_view level, std::string_view code) {
  if (level == "error") {
    return true;
  }
  return code == "NetStream.Play.Failed" ||
         code == "NetStream.Play.StreamNotFound" ||
         code == "NetStream.Play.BadName" ||
         code == "NetStream.Play.FileStructureInvalid" ||
         code == "NetStream.Play.NoSupportedTrackFound" ||
         code == "NetStream.Failed" || code == "NetConnection.Connect.Failed" ||
         code == "NetConnection.Connect.Rejected" ||
         code == "NetConnection.Connect.InvalidApp" ||
         code == "NetConnection.Connect.AppShutdown";
}

}

namespace {

struct BasicHeader {
  uint8_t format = 0;
  uint32_t chunk_stream = 0;
  std::size_t size = 0;
};

std::optional<BasicHeader> ReadBasicHeader(std::span<const uint8_t> window) {
  if (window.empty()) {
    return std::nullopt;
  }
  BasicHeader header;
  header.format = window[0] >> 6;
  header.chunk_stream = window[0] & 0x3F;
  header.size = 1;
  if (header.chunk_stream == 0) {
    if (window.size() < 2) {
      return std::nullopt;
    }
    header.chunk_stream = 64 + window[1];
    header.size = 2;
  } else if (header.chunk_stream == 1) {
    if (window.size() < 3) {
      return std::nullopt;
    }
    header.chunk_stream =
        64 + window[1] + (static_cast<uint32_t>(window[2]) << 8);
    header.size = 3;
  }
  return header;
}

struct Authority {
  std::string_view host;
  std::string_view port;
  bool has_port = false;
};

std::optional<Authority> SplitAuthority(std::string_view authority) {
  Authority result;
  if (!authority.empty() && authority.front() == '[') {
    const std::size_t close = authority.find(']');
    if (close == std::string_view::npos) {
      return std::nullopt;
    }
    result.host = authority.substr(1, close - 1);
    const std::string_view after = authority.substr(close + 1);
    if (!after.empty()) {
      if (after.front() != ':') {
        return std::nullopt;
      }
      result.port = after.substr(1);
      result.has_port = true;
    }
    return result;
  }
  const std::size_t colon = authority.rfind(':');
  if (colon == std::string_view::npos) {
    result.host = authority;
    return result;
  }
  result.host = authority.substr(0, colon);
  result.port = authority.substr(colon + 1);
  result.has_port = true;
  return result;
}

bool ParseScheme(std::string_view scheme, RtmpUrl& url) {
  if (EqualsIgnoreCase(scheme, "rtmp")) {
    url.secure = false;
    url.port = kDefaultRtmpPort;
    return true;
  }
  if (EqualsIgnoreCase(scheme, "rtmps")) {
    url.secure = true;
    url.port = kDefaultRtmpsPort;
    return true;
  }
  return false;
}

}

std::optional<RtmpUrl> ParseRtmpUrl(std::string_view url) {
  const std::size_t scheme_end = url.find("://");
  if (scheme_end == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view scheme = url.substr(0, scheme_end);
  RtmpUrl parsed;
  if (!ParseScheme(scheme, parsed)) {
    return std::nullopt;
  }
  std::string_view rest = url.substr(scheme_end + 3);
  rest = rest.substr(0, rest.find('#'));
  const std::size_t path_start = rest.find('/');
  if (path_start == std::string_view::npos) {
    return std::nullopt;
  }
  std::string_view authority = rest.substr(0, path_start);
  const std::string_view path = rest.substr(path_start + 1);
  const std::size_t at = authority.rfind('@');
  if (at != std::string_view::npos) {
    authority.remove_prefix(at + 1);
  }
  const std::optional<Authority> split = SplitAuthority(authority);
  if (!split.has_value() || split->host.empty() ||
      !std::ranges::all_of(split->host, IsHostByte)) {
    return std::nullopt;
  }
  if (split->has_port) {
    const std::optional<uint16_t> port = ParsePort(split->port);
    if (!port.has_value()) {
      return std::nullopt;
    }
    parsed.port = *port;
  }
  parsed.host = std::string(split->host);
  const std::size_t app_end = path.find('/');
  if (app_end == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view app = path.substr(0, app_end);
  const std::string_view stream = path.substr(app_end + 1);
  if (app.empty() || stream.empty() || stream.front() == '?') {
    return std::nullopt;
  }
  parsed.app = std::string(app);
  parsed.stream = std::string(stream);
  parsed.tc_url = std::string(scheme) + "://" + std::string(authority) + "/" +
                  std::string(app);
  return parsed;
}

RtmpPlayClient::RtmpPlayClient(RtmpPlayConfig config)
    : config_(std::move(config)), random_(config_.random_seed) {}

void RtmpPlayClient::Fail(RtmpFailure failure, std::string message) {
  if (state_ == RtmpState::kFailed) {
    return;
  }
  state_ = RtmpState::kFailed;
  failure_ = failure;
  failure_message_ = std::move(message);
}

void RtmpPlayClient::End() {
  if (!Finished()) {
    state_ = RtmpState::kEnded;
  }
}

void RtmpPlayClient::Start() {
  if (state_ != RtmpState::kIdle) {
    return;
  }
  output_.push_back(kRtmpVersion);
  PutU32(output_, 0);
  PutU32(output_, 0);
  for (std::size_t i = 8; i < kRtmpHandshakeSize; ++i) {
    output_.push_back(static_cast<uint8_t>(random_()));
  }
  stats_.bytes_sent += output_.size();
  state_ = RtmpState::kAwaitServerHello;
}

std::vector<uint8_t> RtmpPlayClient::TakeOutput() {
  std::vector<uint8_t> taken;
  taken.swap(output_);
  return taken;
}

std::vector<uint8_t> RtmpPlayClient::TakeFlv() {
  std::vector<uint8_t> taken;
  taken.swap(flv_);
  return taken;
}

bool RtmpPlayClient::Receive(std::span<const uint8_t> data) {
  if (state_ == RtmpState::kFailed) {
    return false;
  }
  if (state_ == RtmpState::kIdle) {
    Fail(RtmpFailure::kProtocol, "the client was not started");
    return false;
  }
  if (Finished()) {
    return true;
  }
  input_.insert(input_.end(), data.begin(), data.end());
  while (!Finished()) {
    const bool handshaking = state_ == RtmpState::kAwaitServerHello ||
                             state_ == RtmpState::kAwaitServerEcho;
    if (!(handshaking ? ConsumeHandshake() : ConsumeChunk())) {
      break;
    }
  }
  Compact();
  return state_ != RtmpState::kFailed;
}

void RtmpPlayClient::Compact() {
  if (input_position_ == 0) {
    return;
  }
  input_.erase(input_.begin(),
               input_.begin() + static_cast<std::ptrdiff_t>(input_position_));
  input_position_ = 0;
}

bool RtmpPlayClient::ConsumeServerHello(std::span<const uint8_t> window) {
  if (window[0] != kRtmpVersion) {
    Fail(RtmpFailure::kProtocol,
         "the server answered with an unsupported RTMP version");
    return false;
  }
  const std::span<const uint8_t> block = window.subspan(1, kRtmpHandshakeSize);
  const std::size_t start = output_.size();
  output_.insert(output_.end(), block.begin(), block.end());
  for (std::size_t i = 4; i < 8; ++i) {
    output_[start + i] = 0;
  }
  stats_.bytes_sent += kRtmpHandshakeSize;
  input_position_ += 1 + kRtmpHandshakeSize;
  state_ = RtmpState::kAwaitServerEcho;
  return true;
}

bool RtmpPlayClient::ConsumeHandshake() {
  const std::span<const uint8_t> window =
      std::span<const uint8_t>(input_).subspan(input_position_);
  if (state_ == RtmpState::kAwaitServerHello) {
    if (window.size() < 1 + kRtmpHandshakeSize) {
      return false;
    }
    return ConsumeServerHello(window);
  }
  if (window.size() < kRtmpHandshakeSize) {
    return false;
  }
  input_position_ += kRtmpHandshakeSize;
  state_ = RtmpState::kConnecting;
  SendConnect();
  return true;
}

namespace {

void ApplyMessageHeader(uint8_t format, std::span<const uint8_t> fields,
                        uint32_t value, bool extended, uint32_t& timestamp,
                        uint32_t& delta, uint32_t& length, uint8_t& type,
                        uint32_t& stream_id) {
  switch (format) {
    case 0:
      timestamp = value;
      delta = 0;
      length = ReadU24(fields, 3);
      type = fields[6];
      stream_id = ReadU32Le(fields, 7);
      break;
    case 1:
      delta = value;
      timestamp += delta;
      length = ReadU24(fields, 3);
      type = fields[6];
      break;
    case 2:
      delta = value;
      timestamp += delta;
      break;
    default:
      if (extended) {
        delta = value;
      }
      timestamp += delta;
      break;
  }
}

constexpr std::array<std::size_t, 4> kChunkHeaderSizes = {11, 7, 3, 0};

}

bool RtmpPlayClient::ConsumeChunk() {
  const std::span<const uint8_t> window =
      std::span<const uint8_t>(input_).subspan(input_position_);
  const std::optional<BasicHeader> basic = ReadBasicHeader(window);
  if (!basic.has_value()) {
    return false;
  }
  const std::size_t header_size = kChunkHeaderSizes.at(basic->format);
  if (window.size() < basic->size + header_size) {
    return false;
  }
  const auto existing = streams_.find(basic->chunk_stream);
  ChunkHeader next;
  if (existing != streams_.end()) {
    next = existing->second.header;
  } else if (streams_.size() >= kMaxRtmpChunkStreams) {
    Fail(RtmpFailure::kProtocol, "the server opened too many chunk streams");
    return false;
  }
  if (basic->format != 0 && !next.has_header) {
    Fail(RtmpFailure::kProtocol,
         "a chunk continues a message that was never started");
    return false;
  }
  const std::span<const uint8_t> fields =
      window.subspan(basic->size, header_size);
  const bool extended = basic->format < 3
                            ? ReadU24(fields, 0) == kExtendedTimestamp
                            : next.extended;
  const std::size_t prefix = basic->size + header_size + (extended ? 4 : 0);
  if (window.size() < prefix) {
    return false;
  }
  const bool continuing = basic->format == 3 && next.partial;
  if (!continuing) {
    uint32_t value = basic->format < 3 ? ReadU24(fields, 0) : 0;
    if (extended) {
      value = ReadU32(window, basic->size + header_size);
    }
    ApplyMessageHeader(basic->format, fields, value, extended, next.timestamp,
                       next.delta, next.length, next.type, next.stream_id);
    next.extended = extended;
    next.has_header = true;
  }
  const std::size_t already = continuing && existing != streams_.end()
                                  ? existing->second.payload.size()
                                  : 0;
  const std::size_t chunk_size =
      std::min<std::size_t>(next.length - already, incoming_chunk_size_);
  if (window.size() < prefix + chunk_size) {
    return false;
  }
  CommitChunk(basic->chunk_stream, next, continuing,
              window.subspan(prefix, chunk_size), prefix + chunk_size);
  return true;
}

void RtmpPlayClient::CommitChunk(uint32_t chunk_stream,
                                 const ChunkHeader& header, bool continuing,
                                 std::span<const uint8_t> body,
                                 std::size_t consumed) {
  ChunkStream& stream = streams_[chunk_stream];
  if (!continuing) {
    stream.payload.clear();
  }
  stream.payload.insert(stream.payload.end(), body.begin(), body.end());
  stream.header = header;
  stream.header.partial = stream.payload.size() < header.length;
  input_position_ += consumed;
  chunk_bytes_ += consumed;
  stats_.bytes_received += consumed;
  ++stats_.chunks;
  if (!stream.header.partial) {
    std::vector<uint8_t> message;
    message.swap(stream.payload);
    ++stats_.messages;
    if (header.type == kAbortMessage) {
      if (message.size() >= 4) {
        const auto aborted = streams_.find(ReadU32(message, 0));
        if (aborted != streams_.end()) {
          aborted->second.payload.clear();
          aborted->second.header.partial = false;
        }
      }
    } else {
      HandleMessage(header.type, header.timestamp, message);
    }
  }
  MaybeAcknowledge();
}

void RtmpPlayClient::MaybeAcknowledge() {
  if (window_size_ == 0 || Finished() ||
      chunk_bytes_ - acknowledged_ < window_size_) {
    return;
  }
  acknowledged_ = chunk_bytes_;
  std::vector<uint8_t> payload;
  PutU32(payload, static_cast<uint32_t>(chunk_bytes_));
  SendControl(kAcknowledgement, payload);
  ++stats_.acknowledgements;
}

void RtmpPlayClient::HandleMessage(uint8_t type, uint32_t timestamp,
                                   std::span<const uint8_t> payload) {
  switch (type) {
    case kSetChunkSize: {
      if (payload.size() < 4) {
        Fail(RtmpFailure::kProtocol, "a chunk size message is truncated");
        return;
      }
      const uint32_t size = ReadU32(payload, 0);
      if (size == 0 || size > kMaxRtmpChunkSize) {
        Fail(RtmpFailure::kProtocol,
             "the server asked for an invalid chunk size");
        return;
      }
      incoming_chunk_size_ = size;
      stats_.incoming_chunk_size = size;
      return;
    }
    case kUserControl:
      HandleUserControl(payload);
      return;
    case kWindowAckSize:
      if (payload.size() >= 4) {
        window_size_ = ReadU32(payload, 0);
      }
      return;
    case kSetPeerBandwidth:
      if (payload.size() >= 4) {
        SendControl(kWindowAckSize, payload.first(4));
      }
      return;
    case kAudioMessage:
    case kVideoMessage:
      if (Streaming() && !payload.empty()) {
        AppendTag(type, timestamp, payload);
      }
      return;
    case kAmf0Data:
      HandleData(payload, timestamp, false);
      return;
    case kAmf3Data:
      HandleData(payload, timestamp, true);
      return;
    case kAmf0Command:
      HandleCommand(payload, false);
      return;
    case kAmf3Command:
      HandleCommand(payload, true);
      return;
    case kAggregateMessage:
      if (Streaming()) {
        HandleAggregate(timestamp, payload);
      }
      return;
    default:
      return;
  }
}

void RtmpPlayClient::HandleUserControl(std::span<const uint8_t> payload) {
  if (payload.size() < 2) {
    return;
  }
  const auto event = static_cast<uint16_t>((payload[0] << 8) | payload[1]);
  if (event == kPingRequest && payload.size() >= 6) {
    std::vector<uint8_t> reply;
    reply.push_back(0);
    reply.push_back(static_cast<uint8_t>(kPingResponse));
    reply.insert(reply.end(), payload.begin() + 2, payload.begin() + 6);
    SendControl(kUserControl, reply);
  } else if (event == kStreamEof && Streaming()) {
    End();
  }
}

void RtmpPlayClient::HandleCommand(std::span<const uint8_t> payload,
                                   bool amf3) {
  if (amf3) {
    if (payload.empty() || payload[0] != 0) {
      return;
    }
    payload = payload.subspan(1);
  }
  const std::vector<Amf0Value> values = ReadAmf0Values(payload);
  if (values.size() < 2 || values[0].type != Amf0Value::Type::kString ||
      values[1].type != Amf0Value::Type::kNumber) {
    return;
  }
  const std::string_view name = values[0].text;
  if (name == "_result") {
    HandleResult(values, values[1].number);
  } else if (name == "_error") {
    HandleCommandError(values);
  } else if (name == "onStatus") {
    const Amf0Value* info = InfoObject(values);
    if (info != nullptr) {
      HandleStatus(
          info->FindString("level").value_or(std::string_view()),
          info->FindString("code").value_or(std::string_view()),
          info->FindString("description").value_or(std::string_view()));
    }
  } else if (name == "close" && Streaming()) {
    End();
  }
}

void RtmpPlayClient::HandleResult(const std::vector<Amf0Value>& values,
                                  double transaction) {
  if (transaction == kConnectTransaction && state_ == RtmpState::kConnecting) {
    HandleConnectResult(values);
  } else if (transaction == kCreateStreamTransaction &&
             state_ == RtmpState::kCreatingStream) {
    HandleCreateStreamResult(values);
  }
}

void RtmpPlayClient::HandleConnectResult(const std::vector<Amf0Value>& values) {
  const Amf0Value* info = InfoObject(values);
  if (info != nullptr) {
    const std::optional<std::string_view> code = info->FindString("code");
    if (code.has_value() && *code != "NetConnection.Connect.Success") {
      Fail(RtmpFailure::kRejected, std::string(*code));
      return;
    }
  }
  state_ = RtmpState::kCreatingStream;
  SendCreateStream();
}

void RtmpPlayClient::HandleCreateStreamResult(
    const std::vector<Amf0Value>& values) {
  if (values.size() < 4 || values[3].type != Amf0Value::Type::kNumber ||
      !std::isfinite(values[3].number) || values[3].number < 1.0 ||
      values[3].number > 4294967295.0) {
    Fail(RtmpFailure::kProtocol, "the server did not return a valid stream id");
    return;
  }
  media_stream_id_ = static_cast<uint32_t>(values[3].number);
  state_ = RtmpState::kPlayRequested;
  SendPlay();
}

void RtmpPlayClient::HandleCommandError(const std::vector<Amf0Value>& values) {
  std::string message = "the server rejected a command";
  const Amf0Value* info = InfoObject(values);
  if (info != nullptr) {
    const std::optional<std::string_view> code = info->FindString("code");
    if (code.has_value()) {
      message = std::string(*code);
    }
  }
  Fail(RtmpFailure::kRejected, std::move(message));
}

void RtmpPlayClient::HandleStatus(std::string_view level, std::string_view code,
                                  std::string_view description) {
  if (code == "NetStream.Play.Start") {
    if (state_ == RtmpState::kPlayRequested) {
      state_ = RtmpState::kPlaying;
      played_ = true;
    }
    return;
  }
  if (IsEndCode(code)) {
    if (Streaming()) {
      End();
    }
    return;
  }
  if (IsFailureCode(level, code)) {
    std::string message(code);
    if (!description.empty() && description.size() <= 200) {
      message += ": ";
      message += description;
    }
    Fail(RtmpFailure::kRejected, std::move(message));
  }
}

void RtmpPlayClient::HandleData(std::span<const uint8_t> payload,
                                uint32_t timestamp, bool amf3) {
  if (!Streaming() || payload.empty()) {
    return;
  }
  if (amf3) {
    if (payload[0] != 0) {
      return;
    }
    payload = payload.subspan(1);
    if (payload.empty()) {
      return;
    }
  }
  AppendTag(kAmf0Data, timestamp, payload);
}

void RtmpPlayClient::HandleAggregate(uint32_t timestamp,
                                     std::span<const uint8_t> payload) {
  std::optional<uint32_t> base;
  while (payload.size() >= kAggregateHeaderSize) {
    const uint8_t type = payload[0];
    const uint32_t size = ReadU24(payload, 1);
    const uint32_t sub_timestamp =
        ReadU24(payload, 4) | (static_cast<uint32_t>(payload[7]) << 24);
    if (payload.size() < kAggregateHeaderSize + size) {
      Fail(RtmpFailure::kProtocol, "an aggregate message is truncated");
      return;
    }
    if (!base.has_value()) {
      base = sub_timestamp;
    }
    const std::span<const uint8_t> body =
        payload.subspan(kAggregateHeaderSize, size);
    if (size > 0 &&
        (type == kAudioMessage || type == kVideoMessage || type == kAmf0Data)) {
      AppendTag(type, timestamp + (sub_timestamp - *base), body);
    }
    const std::size_t consumed = kAggregateHeaderSize + size;
    payload = payload.subspan(std::min(payload.size(), consumed + 4));
  }
}

void RtmpPlayClient::AppendTag(uint8_t type, uint32_t timestamp,
                               std::span<const uint8_t> payload) {
  if (!header_written_) {
    static constexpr std::array<uint8_t, 13> kFlvHeader = {
        'F', 'L', 'V', 1, 0x05, 0, 0, 0, 9, 0, 0, 0, 0};
    flv_.insert(flv_.end(), kFlvHeader.begin(), kFlvHeader.end());
    stats_.flv_bytes += kFlvHeader.size();
    header_written_ = true;
  }
  const std::size_t before = flv_.size();
  flv_.push_back(type);
  PutU24(flv_, static_cast<uint32_t>(payload.size()));
  PutU24(flv_, timestamp & 0xFFFFFF);
  flv_.push_back(static_cast<uint8_t>(timestamp >> 24));
  PutU24(flv_, 0);
  flv_.insert(flv_.end(), payload.begin(), payload.end());
  PutU32(flv_, static_cast<uint32_t>(kFlvTagHeaderSize + payload.size()));
  stats_.flv_bytes += flv_.size() - before;
  if (type == kAudioMessage) {
    ++stats_.audio_tags;
  } else if (type == kVideoMessage) {
    ++stats_.video_tags;
  } else {
    ++stats_.script_tags;
  }
}

void RtmpPlayClient::SendMessage(uint32_t chunk_stream, uint8_t type,
                                 uint32_t stream_id, uint32_t timestamp,
                                 std::span<const uint8_t> payload) {
  const std::size_t start = output_.size();
  const bool extended = timestamp >= kExtendedTimestamp;
  const auto basic = [&](uint8_t format) {
    if (chunk_stream < 64) {
      output_.push_back(static_cast<uint8_t>((format << 6) | chunk_stream));
    } else if (chunk_stream < 320) {
      output_.push_back(static_cast<uint8_t>(format << 6));
      output_.push_back(static_cast<uint8_t>(chunk_stream - 64));
    } else {
      output_.push_back(static_cast<uint8_t>((format << 6) | 1));
      output_.push_back(static_cast<uint8_t>((chunk_stream - 64) & 0xFF));
      output_.push_back(static_cast<uint8_t>((chunk_stream - 64) >> 8));
    }
  };
  basic(0);
  PutU24(output_, std::min(timestamp, kExtendedTimestamp));
  PutU24(output_, static_cast<uint32_t>(payload.size()));
  output_.push_back(type);
  PutU32Le(output_, stream_id);
  if (extended) {
    PutU32(output_, timestamp);
  }
  std::size_t offset = 0;
  do {
    if (offset > 0) {
      basic(3);
      if (extended) {
        PutU32(output_, timestamp);
      }
    }
    const std::span<const uint8_t> part = payload.subspan(
        offset,
        std::min<std::size_t>(kOutgoingChunkSize, payload.size() - offset));
    output_.insert(output_.end(), part.begin(), part.end());
    offset += part.size();
  } while (offset < payload.size());
  stats_.bytes_sent += output_.size() - start;
}

void RtmpPlayClient::SendControl(uint8_t type,
                                 std::span<const uint8_t> payload) {
  SendMessage(kControlChunkStream, type, 0, 0, payload);
}

void RtmpPlayClient::SendCommandMessage(uint32_t chunk_stream,
                                        uint32_t stream_id,
                                        std::span<const uint8_t> payload) {
  SendMessage(chunk_stream, kAmf0Command, stream_id, 0, payload);
}

void RtmpPlayClient::SendConnect() {
  std::vector<Amf0Property> properties;
  properties.push_back(
      {.name = "app", .value = Amf0Value::String(config_.app)});
  properties.push_back(
      {.name = "type", .value = Amf0Value::String("nonprivate")});
  properties.push_back(
      {.name = "flashVer", .value = Amf0Value::String(config_.flash_version)});
  properties.push_back(
      {.name = "tcUrl", .value = Amf0Value::String(config_.tc_url)});
  properties.push_back({.name = "fpad", .value = Amf0Value::Boolean(false)});
  properties.push_back(
      {.name = "capabilities", .value = Amf0Value::Number(15.0)});
  properties.push_back(
      {.name = "audioCodecs", .value = Amf0Value::Number(4071.0)});
  properties.push_back(
      {.name = "videoCodecs", .value = Amf0Value::Number(252.0)});
  properties.push_back(
      {.name = "videoFunction", .value = Amf0Value::Number(1.0)});
  properties.push_back(
      {.name = "fourCcList",
       .value = Amf0Value::StrictArray({Amf0Value::String("av01"),
                                        Amf0Value::String("hvc1"),
                                        Amf0Value::String("vp09")})});
  std::vector<uint8_t> window;
  PutU32(window, 2500000);
  SendControl(kWindowAckSize, window);
  const std::vector<uint8_t> payload =
      CommandPayload("connect", kConnectTransaction,
                     {Amf0Value::Object(std::move(properties))});
  SendCommandMessage(kCommandChunkStream, 0, payload);
}

void RtmpPlayClient::SendCreateStream() {
  const std::vector<uint8_t> payload = CommandPayload(
      "createStream", kCreateStreamTransaction, {Amf0Value::Null()});
  SendCommandMessage(kCommandChunkStream, 0, payload);
}

void RtmpPlayClient::SendPlay() {
  std::vector<uint8_t> buffer;
  buffer.push_back(0);
  buffer.push_back(static_cast<uint8_t>(kSetBufferLength));
  PutU32(buffer, media_stream_id_);
  PutU32(buffer, config_.buffer_ms);
  SendControl(kUserControl, buffer);
  const std::vector<uint8_t> payload =
      CommandPayload("play", 0.0,
                     {Amf0Value::Null(), Amf0Value::String(config_.stream),
                      Amf0Value::Number(config_.start)});
  SendCommandMessage(kPlayChunkStream, media_stream_id_, payload);
}

}
