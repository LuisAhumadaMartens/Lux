#ifndef PENUMBRA_PROTOCOL_RTMP_H_
#define PENUMBRA_PROTOCOL_RTMP_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/protocol/amf0.h"

namespace penumbra::protocol {

inline constexpr uint16_t kDefaultRtmpPort = 1935;
inline constexpr uint16_t kDefaultRtmpsPort = 443;
inline constexpr std::size_t kRtmpHandshakeSize = 1536;
inline constexpr uint32_t kDefaultRtmpChunkSize = 128;
inline constexpr uint32_t kMaxRtmpChunkSize = 0x1000000;
inline constexpr std::size_t kMaxRtmpChunkStreams = 64;

struct RtmpUrl {
  bool secure = false;
  std::string host;
  uint16_t port = kDefaultRtmpPort;
  std::string app;
  std::string stream;
  std::string tc_url;
};

[[nodiscard]] std::optional<RtmpUrl> ParseRtmpUrl(std::string_view url);

enum class RtmpState {
  kIdle,
  kAwaitServerHello,
  kAwaitServerEcho,
  kConnecting,
  kCreatingStream,
  kPlayRequested,
  kPlaying,
  kEnded,
  kFailed,
};

enum class RtmpFailure {
  kNone,
  kProtocol,
  kRejected,
};

struct RtmpPlayConfig {
  std::string app;
  std::string stream;
  std::string tc_url;
  std::string flash_version = "LNX 10,0,32,18";
  uint32_t buffer_ms = 1000;
  double start = -2.0;
  uint64_t random_seed = 1;
};

struct RtmpStats {
  uint64_t bytes_received = 0;
  uint64_t bytes_sent = 0;
  uint64_t chunks = 0;
  uint64_t messages = 0;
  uint64_t audio_tags = 0;
  uint64_t video_tags = 0;
  uint64_t script_tags = 0;
  uint64_t acknowledgements = 0;
  uint64_t flv_bytes = 0;
  uint32_t incoming_chunk_size = kDefaultRtmpChunkSize;
};

class RtmpPlayClient {
 public:
  explicit RtmpPlayClient(RtmpPlayConfig config);

  void Start();
  bool Receive(std::span<const uint8_t> data);
  [[nodiscard]] std::vector<uint8_t> TakeOutput();
  [[nodiscard]] std::vector<uint8_t> TakeFlv();

  [[nodiscard]] RtmpState State() const { return state_; }
  [[nodiscard]] bool Playing() const { return state_ == RtmpState::kPlaying; }
  [[nodiscard]] bool Played() const { return played_; }
  [[nodiscard]] bool Finished() const {
    return state_ == RtmpState::kEnded || state_ == RtmpState::kFailed;
  }
  [[nodiscard]] RtmpFailure Failure() const { return failure_; }
  [[nodiscard]] const std::string& FailureMessage() const {
    return failure_message_;
  }
  [[nodiscard]] const RtmpStats& Stats() const { return stats_; }

 private:
  struct ChunkHeader {
    uint32_t timestamp = 0;
    uint32_t delta = 0;
    uint32_t length = 0;
    uint32_t stream_id = 0;
    uint8_t type = 0;
    bool extended = false;
    bool has_header = false;
    bool partial = false;
  };

  struct ChunkStream {
    ChunkHeader header;
    std::vector<uint8_t> payload;
  };

  void Fail(RtmpFailure failure, std::string message);
  void End();
  bool ConsumeHandshake();
  bool ConsumeServerHello(std::span<const uint8_t> window);
  bool ConsumeChunk();
  void CommitChunk(uint32_t chunk_stream, const ChunkHeader& header,
                   bool continuing, std::span<const uint8_t> body,
                   std::size_t consumed);
  void Compact();
  [[nodiscard]] bool Streaming() const {
    return state_ == RtmpState::kPlayRequested || state_ == RtmpState::kPlaying;
  }
  void HandleMessage(uint8_t type, uint32_t timestamp,
                     std::span<const uint8_t> payload);
  void HandleUserControl(std::span<const uint8_t> payload);
  void HandleCommand(std::span<const uint8_t> payload, bool amf3);
  void HandleResult(const std::vector<Amf0Value>& values, double transaction);
  void HandleConnectResult(const std::vector<Amf0Value>& values);
  void HandleCreateStreamResult(const std::vector<Amf0Value>& values);
  void HandleCommandError(const std::vector<Amf0Value>& values);
  void HandleData(std::span<const uint8_t> payload, uint32_t timestamp,
                  bool amf3);
  void HandleAggregate(uint32_t timestamp, std::span<const uint8_t> payload);
  void HandleStatus(std::string_view level, std::string_view code,
                    std::string_view description);
  void AppendTag(uint8_t type, uint32_t timestamp,
                 std::span<const uint8_t> payload);
  void SendMessage(uint32_t chunk_stream, uint8_t type, uint32_t stream_id,
                   uint32_t timestamp, std::span<const uint8_t> payload);
  void SendControl(uint8_t type, std::span<const uint8_t> payload);
  void SendCommandMessage(uint32_t chunk_stream, uint32_t stream_id,
                          std::span<const uint8_t> payload);
  void SendConnect();
  void SendCreateStream();
  void SendPlay();
  void MaybeAcknowledge();

  RtmpPlayConfig config_;
  std::mt19937_64 random_;
  RtmpState state_ = RtmpState::kIdle;
  RtmpFailure failure_ = RtmpFailure::kNone;
  std::string failure_message_;
  RtmpStats stats_;
  std::vector<uint8_t> input_;
  std::size_t input_position_ = 0;
  std::vector<uint8_t> output_;
  std::vector<uint8_t> flv_;
  std::map<uint32_t, ChunkStream> streams_;
  uint32_t incoming_chunk_size_ = kDefaultRtmpChunkSize;
  uint32_t window_size_ = 0;
  uint64_t acknowledged_ = 0;
  uint64_t chunk_bytes_ = 0;
  uint32_t media_stream_id_ = 0;
  bool header_written_ = false;
  bool played_ = false;
};

}

#endif
