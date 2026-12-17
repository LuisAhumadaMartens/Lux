#ifndef PENUMBRA_PROTOCOL_RTSP_CLIENT_H_
#define PENUMBRA_PROTOCOL_RTSP_CLIENT_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtsp_auth.h"
#include "penumbra/protocol/rtsp_message.h"
#include "penumbra/protocol/sdp.h"

namespace penumbra::protocol {

enum class RtspTransportMode {
  kAuto,
  kUdp,
  kTcp,
};

enum class RtspErrorKind {
  kNone,
  kUnauthorized,
  kForbidden,
  kNotFound,
  kServer,
  kProtocol,
  kUnsupportedMedia,
  kUnsupportedTransport,
  kTimeout,
};

enum class RtspClientState {
  kIdle,
  kOptions,
  kDescribe,
  kSetup,
  kPlay,
  kPlaying,
  kTearingDown,
  kClosed,
  kFailed,
};

struct RtspClientConfig {
  std::string url;
  RtspCredentials credentials;
  std::shared_ptr<DigestHasher> digest_hasher;
  RtspTransportMode transport = RtspTransportMode::kAuto;
  int64_t udp_fallback_timeout_us = 3000000;
  int64_t request_timeout_us = 10000000;
  int64_t default_session_timeout_us = 60000000;
  uint16_t client_port_base = 0;
  std::string client_nonce;
  std::string user_agent;
  uint32_t max_redirects = 5;
};

struct RtspTrack {
  uint32_t index = 0;
  std::string media_type;
  std::string control_url;
  RtpPayloadFormat format;
  bool interleaved = false;
  uint8_t rtp_channel = 0;
  uint8_t rtcp_channel = 1;
  uint16_t client_rtp_port = 0;
  uint16_t client_rtcp_port = 0;
  uint16_t server_rtp_port = 0;
  uint16_t server_rtcp_port = 0;
};

struct RtspAction {
  enum class Kind {
    kSendControl,
    kBindUdp,
    kUnbindUdp,
    kTracksReady,
    kPlaying,
    kMedia,
    kTransportFallback,
    kFailed,
    kClosed,
  };

  Kind kind = Kind::kClosed;
  std::string control_bytes;
  std::vector<RtspTrack> tracks;
  uint32_t track = 0;
  bool rtcp = false;
  std::vector<uint8_t> payload;
  RtspErrorKind error = RtspErrorKind::kNone;
  int status = 0;
};

class RtspClient {
 public:
  explicit RtspClient(RtspClientConfig config);

  void Start(int64_t now_us);

  void Stop(int64_t now_us);

  void OnControlBytes(std::span<const uint8_t> bytes, int64_t now_us);

  void OnUdpMedia(int64_t now_us);

  void OnTick(int64_t now_us);

  void OnUdpBindFailed(uint32_t track, int64_t now_us);

  [[nodiscard]] std::vector<RtspAction> TakeActions();

  [[nodiscard]] std::optional<int64_t> NextDeadlineUs() const;

  [[nodiscard]] RtspClientState State() const { return state_; }

  [[nodiscard]] const std::vector<RtspTrack>& Tracks() const { return tracks_; }

  [[nodiscard]] bool UsingUdp() const { return using_udp_; }

  [[nodiscard]] const std::string& SessionId() const { return session_id_; }

 private:
  struct PendingRequest {
    std::string method;
    std::string uri;
    RtspHeaders headers;
    uint32_t cseq = 0;
    int64_t sent_us = 0;
  };

  void SendRequest(std::string method, std::string uri, RtspHeaders headers,
                   int64_t now_us);
  void Transmit(PendingRequest& request, int64_t now_us);
  void HandleResponse(const RtspResponse& response, int64_t now_us);
  void HandleServerRequest(const RtspServerRequest& request, int64_t now_us);
  void HandleUnauthorized(const RtspResponse& response, int64_t now_us);
  void HandleDescribe(const RtspResponse& response, int64_t now_us);
  void HandleSetup(const RtspResponse& response, int64_t now_us);
  void HandlePlay(const RtspResponse& response, int64_t now_us);
  void SetupTrack(std::size_t index, int64_t now_us);
  void BeginSetup(bool udp, int64_t now_us);
  void Fail(RtspErrorKind error, int status);
  void Route(const RtspInterleavedFrame& frame);
  [[nodiscard]] std::string AggregateUrl() const;
  void ParseSession(const RtspResponse& response);

  RtspClientConfig config_;
  RtspClientState state_ = RtspClientState::kIdle;
  RtspStreamParser parser_;
  std::vector<RtspAction> actions_;
  std::optional<PendingRequest> pending_;
  std::optional<RtspAuthenticator> authenticator_;
  std::vector<RtspTrack> tracks_;
  std::string request_url_;
  std::string content_base_;
  std::string session_control_;
  std::string session_id_;
  uint32_t next_cseq_ = 1;
  uint32_t redirects_ = 0;
  std::size_t setup_index_ = 0;
  bool using_udp_ = false;
  bool udp_media_seen_ = false;
  bool get_parameter_supported_ = false;
  bool restart_over_tcp_ = false;
  bool has_finite_range_ = false;
  int64_t session_timeout_us_ = 0;
  int64_t next_keepalive_us_ = 0;
  int64_t udp_deadline_us_ = 0;
  bool keepalive_pending_ = false;
};

}

#endif
