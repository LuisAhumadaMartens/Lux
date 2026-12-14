#ifndef TEST_PENUMBRA_PROTOCOL_RTMP_FAKE_SERVER_H_
#define TEST_PENUMBRA_PROTOCOL_RTMP_FAKE_SERVER_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/protocol/amf0.h"
#include "penumbra/protocol/rtmp.h"

namespace penumbra::protocol::testing {

inline void AppendU24(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value >> 16));
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

inline void AppendU32(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value >> 24));
  AppendU24(out, value);
}

inline void AppendU32Le(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value));
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value >> 16));
  out.push_back(static_cast<uint8_t>(value >> 24));
}

inline void AppendBasicHeader(std::vector<uint8_t>& out, uint8_t format,
                              uint32_t chunk_stream) {
  if (chunk_stream < 64) {
    out.push_back(static_cast<uint8_t>((format << 6) | chunk_stream));
  } else if (chunk_stream < 320) {
    out.push_back(static_cast<uint8_t>(format << 6));
    out.push_back(static_cast<uint8_t>(chunk_stream - 64));
  } else {
    out.push_back(static_cast<uint8_t>((format << 6) | 1));
    out.push_back(static_cast<uint8_t>((chunk_stream - 64) & 0xFF));
    out.push_back(static_cast<uint8_t>((chunk_stream - 64) >> 8));
  }
}

inline std::vector<uint8_t> ServerHello(uint8_t version = 3,
                                        uint8_t fill = 0x5A) {
  std::vector<uint8_t> out;
  out.push_back(version);
  AppendU32(out, 0);
  AppendU32(out, 0);
  for (std::size_t i = 8; i < kRtmpHandshakeSize; ++i) {
    out.push_back(static_cast<uint8_t>(fill + i));
  }
  return out;
}

inline std::vector<uint8_t> ServerEcho(std::span<const uint8_t> client_hello) {
  std::vector<uint8_t> out(client_hello.begin() + 1, client_hello.end());
  return out;
}

class FakeRtmpServer {
 public:
  explicit FakeRtmpServer(uint32_t chunk_size = kDefaultRtmpChunkSize)
      : chunk_size_(chunk_size) {}

  [[nodiscard]] std::vector<uint8_t> Message(
      uint32_t chunk_stream, uint8_t type, uint32_t stream_id,
      uint32_t timestamp, std::span<const uint8_t> payload) const {
    std::vector<uint8_t> out;
    const bool extended = timestamp >= 0xFFFFFF;
    AppendBasicHeader(out, 0, chunk_stream);
    AppendU24(out, extended ? 0xFFFFFF : timestamp);
    AppendU24(out, static_cast<uint32_t>(payload.size()));
    out.push_back(type);
    AppendU32Le(out, stream_id);
    if (extended) {
      AppendU32(out, timestamp);
    }
    std::size_t offset = 0;
    do {
      if (offset > 0) {
        AppendBasicHeader(out, 3, chunk_stream);
        if (extended) {
          AppendU32(out, timestamp);
        }
      }
      const std::size_t length =
          std::min<std::size_t>(chunk_size_, payload.size() - offset);
      out.insert(
          out.end(), payload.begin() + static_cast<std::ptrdiff_t>(offset),
          payload.begin() + static_cast<std::ptrdiff_t>(offset + length));
      offset += length;
    } while (offset < payload.size());
    return out;
  }

  [[nodiscard]] std::vector<uint8_t> Control(
      uint8_t type, std::span<const uint8_t> payload) const {
    return Message(2, type, 0, 0, payload);
  }

  [[nodiscard]] std::vector<uint8_t> SetChunkSize(uint32_t size) {
    std::vector<uint8_t> payload;
    AppendU32(payload, size);
    std::vector<uint8_t> out = Control(1, payload);
    chunk_size_ = size;
    return out;
  }

  [[nodiscard]] std::vector<uint8_t> WindowAckSize(uint32_t size) const {
    std::vector<uint8_t> payload;
    AppendU32(payload, size);
    return Control(5, payload);
  }

  [[nodiscard]] std::vector<uint8_t> PeerBandwidth(uint32_t size) const {
    std::vector<uint8_t> payload;
    AppendU32(payload, size);
    payload.push_back(2);
    return Control(6, payload);
  }

  [[nodiscard]] std::vector<uint8_t> UserControl(
      uint16_t event, std::span<const uint8_t> data) const {
    std::vector<uint8_t> payload;
    payload.push_back(static_cast<uint8_t>(event >> 8));
    payload.push_back(static_cast<uint8_t>(event));
    payload.insert(payload.end(), data.begin(), data.end());
    return Control(4, payload);
  }

  [[nodiscard]] static std::vector<uint8_t> CommandBody(
      std::string_view name, double transaction,
      const std::vector<Amf0Value>& arguments) {
    std::vector<uint8_t> payload;
    WriteAmf0Value(Amf0Value::String(name), payload);
    WriteAmf0Value(Amf0Value::Number(transaction), payload);
    for (const Amf0Value& argument : arguments) {
      WriteAmf0Value(argument, payload);
    }
    return payload;
  }

  [[nodiscard]] std::vector<uint8_t> Command(
      std::string_view name, double transaction,
      const std::vector<Amf0Value>& arguments, uint32_t stream_id = 0) const {
    return Message(3, 20, stream_id, 0,
                   CommandBody(name, transaction, arguments));
  }

  [[nodiscard]] std::vector<uint8_t> ConnectResult(
      std::string_view code = "NetConnection.Connect.Success") const {
    return Command(
        "_result", 1.0,
        {Amf0Value::Object({{.name = "fmsVer",
                             .value = Amf0Value::String("FMS/3,5,7,7009")}}),
         Amf0Value::Object(
             {{.name = "level", .value = Amf0Value::String("status")},
              {.name = "code", .value = Amf0Value::String(code)}})});
  }

  [[nodiscard]] std::vector<uint8_t> CreateStreamResult(
      double stream_id) const {
    return Command("_result", 2.0,
                   {Amf0Value::Null(), Amf0Value::Number(stream_id)});
  }

  [[nodiscard]] std::vector<uint8_t> Status(std::string_view code,
                                            std::string_view level = "status",
                                            uint32_t stream_id = 1) const {
    return Command(
        "onStatus", 0.0,
        {Amf0Value::Null(),
         Amf0Value::Object(
             {{.name = "level", .value = Amf0Value::String(level)},
              {.name = "code", .value = Amf0Value::String(code)},
              {.name = "description", .value = Amf0Value::String("detail")}})},
        stream_id);
  }

 private:
  uint32_t chunk_size_;
};

struct ClientMessage {
  uint32_t chunk_stream = 0;
  uint8_t type = 0;
  uint32_t stream_id = 0;
  uint32_t timestamp = 0;
  std::vector<uint8_t> payload;
};

inline std::vector<ClientMessage> DecodeClientMessages(
    std::span<const uint8_t> bytes,
    uint32_t chunk_size = kDefaultRtmpChunkSize) {
  std::vector<ClientMessage> messages;
  struct Partial {
    ClientMessage message;
    uint32_t length = 0;
  };
  std::vector<std::pair<uint32_t, Partial>> partials;
  std::size_t pos = 0;
  while (pos < bytes.size()) {
    const uint8_t format = bytes[pos] >> 6;
    uint32_t chunk_stream = bytes[pos] & 0x3F;
    ++pos;
    if (chunk_stream == 0) {
      chunk_stream = 64 + bytes[pos++];
    } else if (chunk_stream == 1) {
      chunk_stream =
          64 + bytes[pos] + (static_cast<uint32_t>(bytes[pos + 1]) << 8);
      pos += 2;
    }
    Partial* partial = nullptr;
    for (auto& entry : partials) {
      if (entry.first == chunk_stream) {
        partial = &entry.second;
      }
    }
    if (format == 0) {
      if (partial == nullptr) {
        partials.emplace_back(chunk_stream, Partial());
        partial = &partials.back().second;
      }
      partial->message = ClientMessage();
      partial->message.chunk_stream = chunk_stream;
      partial->message.timestamp =
          (static_cast<uint32_t>(bytes[pos]) << 16) |
          (static_cast<uint32_t>(bytes[pos + 1]) << 8) | bytes[pos + 2];
      partial->length = (static_cast<uint32_t>(bytes[pos + 3]) << 16) |
                        (static_cast<uint32_t>(bytes[pos + 4]) << 8) |
                        bytes[pos + 5];
      partial->message.type = bytes[pos + 6];
      partial->message.stream_id =
          static_cast<uint32_t>(bytes[pos + 7]) |
          (static_cast<uint32_t>(bytes[pos + 8]) << 8) |
          (static_cast<uint32_t>(bytes[pos + 9]) << 16) |
          (static_cast<uint32_t>(bytes[pos + 10]) << 24);
      pos += 11;
      if (partial->message.timestamp == 0xFFFFFF) {
        partial->message.timestamp =
            (static_cast<uint32_t>(bytes[pos]) << 24) |
            (static_cast<uint32_t>(bytes[pos + 1]) << 16) |
            (static_cast<uint32_t>(bytes[pos + 2]) << 8) | bytes[pos + 3];
        pos += 4;
      }
    } else if (partial != nullptr && partial->message.timestamp >= 0xFFFFFF) {
      pos += 4;
    }
    if (partial == nullptr) {
      break;
    }
    const std::size_t take = std::min<std::size_t>(
        chunk_size, partial->length - partial->message.payload.size());
    partial->message.payload.insert(
        partial->message.payload.end(),
        bytes.begin() + static_cast<std::ptrdiff_t>(pos),
        bytes.begin() + static_cast<std::ptrdiff_t>(pos + take));
    pos += take;
    if (partial->message.payload.size() == partial->length) {
      messages.push_back(partial->message);
    }
  }
  return messages;
}

}

#endif
