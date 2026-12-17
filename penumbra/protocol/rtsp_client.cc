#include "penumbra/protocol/rtsp_client.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtsp_auth.h"
#include "penumbra/protocol/rtsp_message.h"
#include "penumbra/protocol/sdp.h"

namespace penumbra::protocol {
namespace {

constexpr int kStatusOk = 200;
constexpr int kStatusMultipleChoices = 300;
constexpr int kStatusUnauthorized = 401;
constexpr int kStatusForbidden = 403;
constexpr int kStatusNotFound = 404;
constexpr int kStatusUnsupportedTransport = 461;
constexpr int kStatusServerError = 500;
constexpr int64_t kMicrosPerSecond = 1000000;
constexpr int64_t kMinKeepaliveUs = 1000000;

std::optional<uint32_t> ParseNumber(std::string_view text) {
  return ParseDecimal(TrimAscii(text));
}

std::optional<std::pair<uint32_t, uint32_t>> ParseRange(std::string_view text) {
  const std::size_t dash = text.find('-');
  const std::optional<uint32_t> first = ParseNumber(text.substr(0, dash));
  if (!first.has_value()) {
    return std::nullopt;
  }
  if (dash == std::string_view::npos) {
    return std::make_pair(*first, *first + 1);
  }
  const std::optional<uint32_t> second = ParseNumber(text.substr(dash + 1));
  if (!second.has_value()) {
    return std::nullopt;
  }
  return std::make_pair(*first, *second);
}

std::optional<std::string_view> TransportParameter(std::string_view transport,
                                                   std::string_view name) {
  std::size_t start = 0;
  while (start <= transport.size()) {
    std::size_t end = transport.find(';', start);
    if (end == std::string_view::npos) {
      end = transport.size();
    }
    const std::string_view item =
        TrimAscii(transport.substr(start, end - start));
    const std::size_t equals = item.find('=');
    if (equals != std::string_view::npos &&
        EqualsIgnoreAsciiCase(item.substr(0, equals), name)) {
      return item.substr(equals + 1);
    }
    start = end + 1;
  }
  return std::nullopt;
}

RtspErrorKind ErrorForStatus(int status) {
  if (status == kStatusUnauthorized) {
    return RtspErrorKind::kUnauthorized;
  }
  if (status == kStatusForbidden) {
    return RtspErrorKind::kForbidden;
  }
  if (status == kStatusNotFound) {
    return RtspErrorKind::kNotFound;
  }
  if (status == kStatusUnsupportedTransport) {
    return RtspErrorKind::kUnsupportedTransport;
  }
  if (status >= kStatusServerError) {
    return RtspErrorKind::kServer;
  }
  return RtspErrorKind::kProtocol;
}

bool IsMethodSupported(std::string_view public_header,
                       std::string_view method) {
  std::size_t start = 0;
  while (start <= public_header.size()) {
    std::size_t end = public_header.find(',', start);
    if (end == std::string_view::npos) {
      end = public_header.size();
    }
    if (EqualsIgnoreAsciiCase(
            TrimAscii(public_header.substr(start, end - start)), method)) {
      return true;
    }
    start = end + 1;
  }
  return false;
}

std::string PortRange(uint16_t first, uint16_t second) {
  return std::to_string(first) + "-" + std::to_string(second);
}

}

RtspClient::RtspClient(RtspClientConfig config)
    : config_(std::move(config)), request_url_(config_.url) {}

void RtspClient::Start(int64_t now_us) {
  if (state_ != RtspClientState::kIdle) {
    return;
  }
  state_ = RtspClientState::kOptions;
  SendRequest("OPTIONS", request_url_, {}, now_us);
}

void RtspClient::Stop(int64_t now_us) {
  if (state_ == RtspClientState::kClosed ||
      state_ == RtspClientState::kFailed) {
    return;
  }
  if (!session_id_.empty()) {
    SendRequest("TEARDOWN", AggregateUrl(), {}, now_us);
  }
  if (using_udp_) {
    for (const RtspTrack& track : tracks_) {
      RtspAction action;
      action.kind = RtspAction::Kind::kUnbindUdp;
      action.track = track.index;
      actions_.push_back(std::move(action));
    }
  }
  state_ = RtspClientState::kClosed;
  pending_.reset();
  RtspAction closed;
  closed.kind = RtspAction::Kind::kClosed;
  actions_.push_back(std::move(closed));
}

void RtspClient::OnControlBytes(std::span<const uint8_t> bytes,
                                int64_t now_us) {
  if (state_ == RtspClientState::kClosed ||
      state_ == RtspClientState::kFailed) {
    return;
  }
  parser_.Feed(bytes);
  while (state_ != RtspClientState::kFailed &&
         state_ != RtspClientState::kClosed) {
    std::optional<RtspEvent> event = parser_.Next();
    if (!event.has_value()) {
      break;
    }
    if (const auto* response = std::get_if<RtspResponse>(&*event)) {
      HandleResponse(*response, now_us);
    } else if (const auto* request = std::get_if<RtspServerRequest>(&*event)) {
      HandleServerRequest(*request, now_us);
    } else {
      Route(std::get<RtspInterleavedFrame>(*event));
    }
  }
  if (parser_.Failed()) {
    Fail(RtspErrorKind::kProtocol, 0);
  }
}

void RtspClient::OnUdpMedia(int64_t now_us) {
  static_cast<void>(now_us);
  udp_media_seen_ = true;
}

void RtspClient::OnUdpBindFailed(uint32_t track, int64_t now_us) {
  static_cast<void>(track);
  if (state_ != RtspClientState::kSetup || !using_udp_) {
    return;
  }
  if (config_.transport != RtspTransportMode::kAuto) {
    Fail(RtspErrorKind::kUnsupportedTransport, 0);
    return;
  }
  restart_over_tcp_ = true;
  RtspAction fallback;
  fallback.kind = RtspAction::Kind::kTransportFallback;
  actions_.push_back(std::move(fallback));
  for (const RtspTrack& item : tracks_) {
    RtspAction unbind;
    unbind.kind = RtspAction::Kind::kUnbindUdp;
    unbind.track = item.index;
    actions_.push_back(std::move(unbind));
  }
  using_udp_ = false;
  if (!session_id_.empty()) {
    state_ = RtspClientState::kTearingDown;
    SendRequest("TEARDOWN", AggregateUrl(), {}, now_us);
    return;
  }
  pending_.reset();
  restart_over_tcp_ = false;
  BeginSetup(false, now_us);
}

void RtspClient::OnTick(int64_t now_us) {
  if (state_ == RtspClientState::kClosed ||
      state_ == RtspClientState::kFailed) {
    return;
  }
  if (pending_.has_value() &&
      now_us - pending_->sent_us >= config_.request_timeout_us) {
    if (state_ == RtspClientState::kTearingDown && restart_over_tcp_) {
      pending_.reset();
      restart_over_tcp_ = false;
      session_id_.clear();
      BeginSetup(false, now_us);
      return;
    }
    if (state_ == RtspClientState::kPlaying) {
      pending_.reset();
    } else {
      Fail(RtspErrorKind::kTimeout, 0);
      return;
    }
  }
  if (state_ != RtspClientState::kPlaying) {
    return;
  }
  if (using_udp_ && !udp_media_seen_ && now_us >= udp_deadline_us_) {
    if (config_.transport == RtspTransportMode::kAuto) {
      restart_over_tcp_ = true;
      RtspAction fallback;
      fallback.kind = RtspAction::Kind::kTransportFallback;
      actions_.push_back(std::move(fallback));
      for (const RtspTrack& track : tracks_) {
        RtspAction unbind;
        unbind.kind = RtspAction::Kind::kUnbindUdp;
        unbind.track = track.index;
        actions_.push_back(std::move(unbind));
      }
      using_udp_ = false;
      pending_.reset();
      state_ = RtspClientState::kTearingDown;
      SendRequest("TEARDOWN", AggregateUrl(), {}, now_us);
    } else {
      Fail(RtspErrorKind::kTimeout, 0);
    }
    return;
  }
  if (!pending_.has_value() && now_us >= next_keepalive_us_) {
    keepalive_pending_ = true;
    SendRequest(get_parameter_supported_ ? "GET_PARAMETER" : "OPTIONS",
                AggregateUrl(), {}, now_us);
    next_keepalive_us_ = now_us + (session_timeout_us_ / 2);
  }
}

std::vector<RtspAction> RtspClient::TakeActions() {
  std::vector<RtspAction> taken;
  taken.swap(actions_);
  return taken;
}

std::optional<int64_t> RtspClient::NextDeadlineUs() const {
  if (state_ == RtspClientState::kClosed ||
      state_ == RtspClientState::kFailed || state_ == RtspClientState::kIdle) {
    return std::nullopt;
  }
  std::optional<int64_t> deadline;
  const auto consider = [&deadline](int64_t value) {
    if (!deadline.has_value() || value < *deadline) {
      deadline = value;
    }
  };
  if (pending_.has_value()) {
    consider(pending_->sent_us + config_.request_timeout_us);
  }
  if (state_ == RtspClientState::kPlaying) {
    if (using_udp_ && !udp_media_seen_) {
      consider(udp_deadline_us_);
    }
    consider(next_keepalive_us_);
  }
  return deadline;
}

void RtspClient::SendRequest(std::string method, std::string uri,
                             RtspHeaders headers, int64_t now_us) {
  PendingRequest request;
  request.method = std::move(method);
  request.uri = std::move(uri);
  request.headers = std::move(headers);
  if (!Transmit(request, now_us)) {
    Fail(RtspErrorKind::kUnauthorized, 0);
    return;
  }
  pending_ = std::move(request);
}

bool RtspClient::Transmit(PendingRequest& request, int64_t now_us) {
  request.cseq = next_cseq_++;
  request.sent_us = now_us;
  RtspRequest message;
  message.method = request.method;
  message.uri = request.uri;
  message.cseq = request.cseq;
  message.headers = request.headers;
  if (!config_.user_agent.empty()) {
    message.headers.emplace_back("User-Agent", config_.user_agent);
  }
  if (!session_id_.empty()) {
    message.headers.emplace_back("Session", session_id_);
  }
  if (authenticator_.has_value()) {
    std::optional<std::string> authorization =
        authenticator_->Authorize(request.method, request.uri);
    if (!authorization.has_value()) {
      return false;
    }
    message.headers.emplace_back("Authorization", std::move(*authorization));
  }
  RtspAction action;
  action.kind = RtspAction::Kind::kSendControl;
  action.control_bytes = FormatRtspRequest(message);
  actions_.push_back(std::move(action));
  return true;
}

void RtspClient::HandleResponse(const RtspResponse& response, int64_t now_us) {
  if (!pending_.has_value()) {
    return;
  }
  const std::optional<std::string_view> cseq = response.Header("CSeq");
  if (cseq.has_value()) {
    const std::optional<uint32_t> value = ParseNumber(*cseq);
    if (!value.has_value() || *value != pending_->cseq) {
      return;
    }
  }
  if (response.status == kStatusUnauthorized &&
      state_ != RtspClientState::kTearingDown) {
    HandleUnauthorized(response, now_us);
    return;
  }
  const PendingRequest request = std::move(*pending_);
  pending_.reset();
  switch (state_) {
    case RtspClientState::kOptions: {
      if (const auto allowed = response.Header("Public")) {
        get_parameter_supported_ = IsMethodSupported(*allowed, "GET_PARAMETER");
      }
      state_ = RtspClientState::kDescribe;
      SendRequest("DESCRIBE", request_url_, {{"Accept", "application/sdp"}},
                  now_us);
      return;
    }
    case RtspClientState::kDescribe:
      if (response.status >= kStatusMultipleChoices && response.status < 400) {
        const auto location = response.Header("Location");
        if (!location.has_value() || redirects_ >= config_.max_redirects) {
          Fail(RtspErrorKind::kProtocol, response.status);
          return;
        }
        ++redirects_;
        request_url_ = std::string(*location);
        SendRequest("DESCRIBE", request_url_, {{"Accept", "application/sdp"}},
                    now_us);
        return;
      }
      HandleDescribe(response, now_us);
      return;
    case RtspClientState::kSetup:
      HandleSetup(response, now_us);
      return;
    case RtspClientState::kPlay:
      HandlePlay(response, now_us);
      return;
    case RtspClientState::kTearingDown:
      if (restart_over_tcp_) {
        restart_over_tcp_ = false;
        session_id_.clear();
        BeginSetup(false, now_us);
      }
      return;
    default:
      keepalive_pending_ = false;
      return;
  }
}

void RtspClient::HandleUnauthorized(const RtspResponse& response,
                                    int64_t now_us) {
  const std::optional<RtspAuthChallenge> challenge =
      ChooseAuthChallenge(response.HeaderValues("WWW-Authenticate"));
  if (!challenge.has_value() || config_.credentials.empty()) {
    Fail(RtspErrorKind::kUnauthorized, response.status);
    return;
  }
  if (authenticator_.has_value() && !challenge->stale) {
    Fail(RtspErrorKind::kUnauthorized, response.status);
    return;
  }
  authenticator_.emplace(*challenge, config_.credentials, config_.client_nonce,
                         config_.digest_hasher);
  if (!authenticator_->CanAuthorize()) {
    Fail(RtspErrorKind::kUnauthorized, response.status);
    return;
  }
  if (!pending_.has_value()) {
    return;
  }
  PendingRequest request = std::move(*pending_);
  if (!Transmit(request, now_us)) {
    Fail(RtspErrorKind::kUnauthorized, response.status);
    return;
  }
  pending_ = std::move(request);
}

void RtspClient::HandleServerRequest(const RtspServerRequest& request,
                                     int64_t now_us) {
  static_cast<void>(now_us);
  uint32_t cseq = 0;
  if (const auto value = request.Header("CSeq")) {
    cseq = ParseNumber(*value).value_or(0);
  }
  RtspAction action;
  action.kind = RtspAction::Kind::kSendControl;
  if (request.method == "TEARDOWN") {
    action.control_bytes = FormatRtspResponse(kStatusOk, "OK", cseq);
    actions_.push_back(std::move(action));
    state_ = RtspClientState::kClosed;
    RtspAction closed;
    closed.kind = RtspAction::Kind::kClosed;
    actions_.push_back(std::move(closed));
    return;
  }
  action.control_bytes = FormatRtspResponse(kStatusOk, "OK", cseq);
  actions_.push_back(std::move(action));
}

void RtspClient::HandleDescribe(const RtspResponse& response, int64_t now_us) {
  if (response.status != kStatusOk) {
    Fail(ErrorForStatus(response.status), response.status);
    return;
  }
  const std::optional<SdpSession> session = ParseSdp(response.body);
  if (!session.has_value()) {
    Fail(RtspErrorKind::kProtocol, response.status);
    return;
  }
  content_base_.clear();
  if (const auto base = response.Header("Content-Base")) {
    content_base_ = std::string(*base);
  } else if (const auto location = response.Header("Content-Location")) {
    content_base_ = std::string(*location);
  }
  session_control_ = session->control;
  has_finite_range_ = session->range_end_seconds.has_value();
  const std::string base = content_base_.empty() ? request_url_ : content_base_;
  tracks_.clear();
  for (const SdpMedia& media : session->media) {
    if (media.type != "video" && media.type != "audio") {
      continue;
    }
    for (const uint8_t payload_type : media.payload_types) {
      std::optional<RtpPayloadFormat> format =
          DescribeRtpPayload(media, payload_type);
      if (!format.has_value()) {
        continue;
      }
      RtspTrack track;
      track.index = static_cast<uint32_t>(tracks_.size());
      track.media_type = media.type;
      track.control_url = ResolveControlUrl(base, media.control);
      track.format = std::move(*format);
      tracks_.push_back(std::move(track));
      break;
    }
  }
  if (tracks_.empty()) {
    Fail(RtspErrorKind::kUnsupportedMedia, response.status);
    return;
  }
  RtspAction ready;
  ready.kind = RtspAction::Kind::kTracksReady;
  ready.tracks = tracks_;
  actions_.push_back(std::move(ready));
  const bool udp = config_.transport != RtspTransportMode::kTcp &&
                   config_.client_port_base != 0;
  if (config_.transport == RtspTransportMode::kUdp && !udp) {
    Fail(RtspErrorKind::kUnsupportedTransport, 0);
    return;
  }
  BeginSetup(udp, now_us);
}

void RtspClient::BeginSetup(bool udp, int64_t now_us) {
  using_udp_ = udp;
  udp_media_seen_ = false;
  state_ = RtspClientState::kSetup;
  setup_index_ = 0;
  SetupTrack(0, now_us);
}

void RtspClient::SetupTrack(std::size_t index, int64_t now_us) {
  RtspTrack& track = tracks_[index];
  std::string transport;
  if (using_udp_) {
    track.interleaved = false;
    track.client_rtp_port =
        static_cast<uint16_t>(config_.client_port_base + (index * 2));
    track.client_rtcp_port = static_cast<uint16_t>(track.client_rtp_port + 1);
    transport = "RTP/AVP;unicast;client_port=" +
                PortRange(track.client_rtp_port, track.client_rtcp_port);
    RtspAction bind;
    bind.kind = RtspAction::Kind::kBindUdp;
    bind.track = track.index;
    bind.tracks.push_back(track);
    actions_.push_back(std::move(bind));
  } else {
    track.interleaved = true;
    track.rtp_channel = static_cast<uint8_t>(index * 2);
    track.rtcp_channel = static_cast<uint8_t>((index * 2) + 1);
    transport = "RTP/AVP/TCP;unicast;interleaved=" +
                PortRange(track.rtp_channel, track.rtcp_channel);
  }
  SendRequest("SETUP", track.control_url, {{"Transport", transport}}, now_us);
}

void RtspClient::ParseSession(const RtspResponse& response) {
  const std::optional<std::string_view> header = response.Header("Session");
  if (!header.has_value()) {
    return;
  }
  const std::size_t semicolon = header->find(';');
  std::string id(TrimAscii(header->substr(0, semicolon)));
  if (id != session_id_ || session_timeout_us_ == 0) {
    session_timeout_us_ = config_.default_session_timeout_us;
  }
  session_id_ = std::move(id);
  if (semicolon != std::string_view::npos) {
    const std::optional<std::string_view> timeout =
        TransportParameter(header->substr(semicolon + 1), "timeout");
    if (timeout.has_value()) {
      const std::optional<uint32_t> seconds = ParseNumber(*timeout);
      if (seconds.has_value() && *seconds > 0) {
        session_timeout_us_ = static_cast<int64_t>(*seconds) * kMicrosPerSecond;
      }
    }
  }
  session_timeout_us_ = std::max(session_timeout_us_, 2 * kMinKeepaliveUs);
}

void RtspClient::HandleSetup(const RtspResponse& response, int64_t now_us) {
  if (response.status == kStatusUnsupportedTransport && using_udp_ &&
      config_.transport == RtspTransportMode::kAuto) {
    OnUdpBindFailed(static_cast<uint32_t>(setup_index_), now_us);
    return;
  }
  if (response.status != kStatusOk) {
    Fail(ErrorForStatus(response.status), response.status);
    return;
  }
  const std::optional<std::string_view> transport =
      response.Header("Transport");
  if (!transport.has_value()) {
    Fail(RtspErrorKind::kProtocol, response.status);
    return;
  }
  if (session_id_.empty() || response.Header("Session").has_value()) {
    ParseSession(response);
  }
  if (session_id_.empty()) {
    Fail(RtspErrorKind::kProtocol, response.status);
    return;
  }
  RtspTrack& track = tracks_[setup_index_];
  if (track.interleaved) {
    const auto channels = TransportParameter(*transport, "interleaved");
    if (!channels.has_value()) {
      Fail(RtspErrorKind::kUnsupportedTransport, response.status);
      return;
    }
    const auto range = ParseRange(*channels);
    if (!range.has_value() || range->first > 255 || range->second > 255) {
      Fail(RtspErrorKind::kProtocol, response.status);
      return;
    }
    track.rtp_channel = static_cast<uint8_t>(range->first);
    track.rtcp_channel = static_cast<uint8_t>(range->second);
  } else if (const auto server_port =
                 TransportParameter(*transport, "server_port")) {
    const auto range = ParseRange(*server_port);
    if (range.has_value() && range->first <= 65535 && range->second <= 65535) {
      track.server_rtp_port = static_cast<uint16_t>(range->first);
      track.server_rtcp_port = static_cast<uint16_t>(range->second);
    }
  }
  ++setup_index_;
  if (setup_index_ < tracks_.size()) {
    SetupTrack(setup_index_, now_us);
    return;
  }
  state_ = RtspClientState::kPlay;
  RtspHeaders headers;
  if (has_finite_range_) {
    headers.emplace_back("Range", "npt=0.000-");
  }
  SendRequest("PLAY", AggregateUrl(), std::move(headers), now_us);
}

void RtspClient::HandlePlay(const RtspResponse& response, int64_t now_us) {
  if (response.status != kStatusOk) {
    Fail(ErrorForStatus(response.status), response.status);
    return;
  }
  state_ = RtspClientState::kPlaying;
  next_keepalive_us_ = now_us + (session_timeout_us_ / 2);
  udp_deadline_us_ = now_us + config_.udp_fallback_timeout_us;
  RtspAction playing;
  playing.kind = RtspAction::Kind::kPlaying;
  playing.tracks = tracks_;
  actions_.push_back(std::move(playing));
}

void RtspClient::Fail(RtspErrorKind error, int status) {
  if (state_ == RtspClientState::kFailed ||
      state_ == RtspClientState::kClosed) {
    return;
  }
  state_ = RtspClientState::kFailed;
  pending_.reset();
  RtspAction action;
  action.kind = RtspAction::Kind::kFailed;
  action.error = error;
  action.status = status;
  actions_.push_back(std::move(action));
}

void RtspClient::Route(const RtspInterleavedFrame& frame) {
  if (state_ != RtspClientState::kPlaying) {
    return;
  }
  for (const RtspTrack& track : tracks_) {
    if (!track.interleaved) {
      continue;
    }
    if (frame.channel == track.rtp_channel ||
        frame.channel == track.rtcp_channel) {
      RtspAction media;
      media.kind = RtspAction::Kind::kMedia;
      media.track = track.index;
      media.rtcp = frame.channel == track.rtcp_channel;
      media.payload = frame.payload;
      actions_.push_back(std::move(media));
      return;
    }
  }
}

std::string RtspClient::AggregateUrl() const {
  const std::string& base =
      content_base_.empty() ? request_url_ : content_base_;
  if (session_control_.empty()) {
    return base;
  }
  return ResolveControlUrl(base, session_control_);
}

}
