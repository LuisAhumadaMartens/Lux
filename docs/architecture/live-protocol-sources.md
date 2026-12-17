# Live protocol components

[ADR-0027](../adr/0027-protocol-scope-and-url-resolution.md) puts the code that opens live network protocols in one
shared native component under `penumbra/protocol/`. Desktop, Android and Apple ports link it, and the web port never
does. Umbra does not reach it: a port wraps its output in the `ByteStream` or `ElementaryStream` provider interfaces.
The component has no dependency except the C++ standard library, and the layering allowlist lists it next to the
Penumbra interface and the reference player as a shared component. Every function takes time as an argument, so tests
drive it without sleeps or a platform clock. Times are microseconds on a monotonic clock chosen by the caller.

This page covers the packet-level pieces that every UDP, RTP and RTSP provider needs. The transport providers
themselves ([#230](https://github.com/LuisAhumadaMartens/lux/issues/230) SRT,
[#231](https://github.com/LuisAhumadaMartens/lux/issues/231) RTMP,
[#232](https://github.com/LuisAhumadaMartens/lux/issues/232) RTSP and
[#233](https://github.com/LuisAhumadaMartens/lux/issues/233) UDP and RTP) build on them.

## RTP and RTCP parsing

`ParseRtpPacket` validates the version, skips contributing sources and the header extension, removes padding, and
returns a view of the payload together with the sequence number, timestamp, synchronisation source, payload type and
marker bit. It returns nothing for a datagram that is truncated, has a wrong version, or carries impossible padding.
`ParseRtcpCompound` walks a compound RTCP datagram, collects sender reports (at most 32 per datagram), notes a
goodbye, and marks the summary truncated when a later packet is cut off or malformed. Both parse untrusted network
input and have the `rtp_packet_fuzzer` target.

## Jitter buffer

`JitterBuffer` restores sequence order for a stream of packets and reports what never arrived.

- Sequence numbers are 16 bits. The buffer extends them to 64 bits relative to the highest sequence seen, so the wrap
  from 65535 to 0 is not a gap.
- A packet whose predecessor has been released goes out on the next `Release` call with no added delay. Packets that
  arrive ahead of a gap wait for the missing ones.
- The reorder window is `network.protocol.jitter_buffer_ms` (default 200 ms). Once the oldest waiting packet has
  waited that long, the gap before it is declared lost. The release carries `lost_before` and `discontinuity`, so the
  pipeline can resynchronise instead of decoding corrupt data. `NextDeadlineUs` tells the caller when to call
  `Release` next.
- `max_packets` bounds memory. When the queue exceeds it, the oldest packet is released early and counted as an
  overflow release.
- A duplicate of a queued packet is dropped, and a packet older than the release point is dropped as late. Both are
  counted.
- A jump of more than 3000 sequence numbers is treated as a restart of the sender. The buffer releases what it holds,
  starts again at the new number and flags the first new packet as a discontinuity.
- The first packet received sets the start of the stream. A packet that arrives later but belongs before it is late.
- `Flush` releases everything in order, for example at the end of a stream or before a reconnect.

`JitterBufferStats` records received, released, duplicate, late, reordered and lost packets, resynchronisations,
overflow releases and the deepest queue.

## Clock recovery

`network.protocol.clock_recovery` selects the source. `ChooseClockSource` maps the mode and what the stream carries
to a source. `auto` prefers RTCP sender reports, then PCR, then none. An explicit `pcr` or `rtcp` that the stream does
not carry returns no source with `fell_back` set, so the caller can log the reason and play without recovery.

`PcrClockRecovery` estimates media time from MPEG-TS programme clock references. It unwraps the 33-bit counter,
subtracts each reference from its arrival time, and takes the minimum of the last 64 offsets, which is the packet
that crossed the network fastest. `MediaTimeUs` returns the media time of any arrival time, and `DriftPpm` reports the
slope of the offset once a full filter window and one second of media have passed. A reference that steps backwards,
or that disagrees with the arrival interval by more than one second, is a discontinuity. The estimator reports it,
forgets its history and locks again on the next sample.

`RtcpClockRecovery` maps RTP timestamps to the sender's wall clock with the latest sender report. The
timestamp difference is signed 32-bit, so a wrap is harmless. `WallClockUs` gives a common axis for several streams,
which is how audio and video from one RTSP session line up. `MediaTimeUs` is relative to the first report. A jump in
the sender's wall clock of more than an hour is reported as a discontinuity, and media time stays continuous across it.

## AMF0

`ReadAmf0Value` and `WriteAmf0Value` convert between bytes and `Amf0Value`, a tagged value that covers the AMF0 types
RTMP commands use: number, boolean, string and long string, object, ECMA array, strict array, null, undefined and date.
References and the AMF3 switch marker are rejected. Nesting is limited to 16 levels, element counts to 4096, and a
strict-array count may not exceed the bytes left, so a hostile length cannot allocate memory. `ReadAmf0Values` reads a
command's value sequence and reports whether it ended cleanly. An ECMA array without its end marker is accepted
because some servers omit it.

## RTMP play client

`RtmpPlayClient` is the sans-I/O core of the RTMP source ([#231](https://github.com/LuisAhumadaMartens/lux/issues/231)).
The caller moves bytes: `Receive` takes what the socket read, `TakeOutput` returns what to send and `TakeFlv` returns
the FLV bytes produced so far. It never reads a clock or a socket, so tests feed it one byte at a time.

- **Handshake.** `Start` queues C0 and C1 (version 3, random bytes from `RtmpPlayConfig::random_seed`). After S0 and S1
  the client answers with C2, which echoes S1, and sends `connect`. S2 is consumed and not validated, because servers
  differ on it.
- **Commands.** `connect` carries `app`, `tcUrl`, `flashVer`, the audio and video codec masks and the Enhanced RTMP
  `fourCcList` (`av01`, `hvc1`, `vp09`). A successful `_result` triggers `createStream`; its stream id triggers a buffer
  length event and `play` with start `-2`, which means live if it is live and recorded otherwise. The URL's query stays
  on the stream name. AMF3-wrapped commands and data are read when their first byte selects AMF0.
- **Chunk stream.** All four chunk header formats, three-byte and two-byte chunk stream ids, extended timestamps on
  every chunk of a message, server chunk size changes (1 to 16 MiB), aborts and at most 64 chunk streams. A chunk is
  only consumed once it is complete, so reads can end anywhere. A message needs its header; a continuation for a chunk
  stream the server never started is a protocol error.
- **Control messages.** Window acknowledgement sizes make the client send acknowledgements once that many chunk bytes
  arrived. Set Peer Bandwidth is answered with a window size, and a ping request with a ping response.
- **Status.** `NetStream.Play.Start` moves to `kPlaying`. `Play.Stop`, `Play.Complete`, `Play.UnpublishNotify`, a stream
  end event or a `close` command end the stream cleanly. An error level, `StreamNotFound`, `BadName`, `Failed`, a
  rejected `connect` or an `_error` result fails it with `RtmpFailure::kRejected` and the server's code. Malformed
  data fails it with `kProtocol`.
- **FLV output.** The first audio, video or data message writes the 13-byte FLV header with both stream flags set. Every
  message becomes one tag with the RTMP timestamp (32 bits, the high byte in the extended field), stream id 0 and the
  previous-tag size. Payloads are copied unchanged, so Enhanced RTMP video and audio headers reach the FLV parser as they
  are. Aggregate messages are split into their tags with timestamps rebased on the message. Media that arrives before
  `play` is ignored.

`ParseRtmpUrl` splits `rtmp://` and `rtmps://` URLs: host (including bracketed IPv6), port (default 1935 or 443),
application (the first path segment), stream name (the rest, with its query) and the `tcUrl`. User information is
dropped. A URL without an application and a stream name is rejected.

`rtmp_stream_fuzzer` runs the URL parser, the AMF0 reader and the whole client over bytes framed from the fuzz input.

## Tests

`penumbra_protocol_test` covers AMF0, the RTMP client against a scripted fake server
(`test/penumbra_protocol/rtmp_fake_server.h`), packet parsing, every jitter-buffer rule above, the clock estimators, and
a seeded simulation of 20 000 packets with 5 % loss, jitter, late bursts, duplicates and a sequence wrap. The simulation
checks that output is strictly ordered, that each `lost_before` equals the gap, and that the counters add up.

`umbra_demux_unittests` carries the simulation on into the pipeline (`TsRtpJitterTest`). A synthetic MPEG-TS stream of
H.264 and AAC is cut into datagrams of seven transport packets, as RTP carries it, and the datagrams go through the
jitter buffer with seeded jitter, duplicates, late arrivals and losses before the bytes reach `TsDemuxer`:

- Reordered and duplicated datagrams come out byte for byte as sent, with no continuity error and no discontinuous
  sample.
- With five datagrams dropped that carry video, the output stays aligned on 188-byte packets, and the video track has
  exactly five samples flagged as discontinuous, one after each gap, with decode times still increasing.
- With 4 % random loss and late bursts beyond the reorder window, the demuxer never stops or loses sync, reports
  continuity errors, and flags no more discontinuities than the jitter buffer reported gaps.

`penumbra_desktop_rtmp_test` runs the desktop provider against the same fake server over loopback TCP, and over TLS with
a certificate that the test generates: full playback compared byte for byte with the expected FLV, a missing stream,
a connection that closes early, a refused connection, a silent server and the connect timeout, cancellation, pausing,
a trusted certificate, an untrusted one, a certificate for another name and one for an IP address.

## RTSP

[ADR-0027](../adr/0027-protocol-scope-and-url-resolution.md) makes RTSP an elementary-stream provider written in Lux's
own C++. The pieces below are sans-IO: they take bytes and times and return bytes and actions, so a port supplies the
sockets and tests drive every transition without a network.

### Messages and descriptions

- `RtspStreamParser` splits the control connection into responses, server requests and `$`-framed interleaved RTP or
  RTCP packets. It is incremental, so a message may arrive in any number of reads. It fails permanently on a malformed
  start line, a header block over 16 KiB, more than 64 headers or a body over 1 MiB, and then discards its input.
  Continuation lines and repeated headers are kept. `FormatRtspRequest`, `FormatRtspResponse` and `FrameInterleaved`
  write the other direction.
- `ParseSdp` reads the session and media sections that RTSP needs: connection addresses, `rtpmap`, `fmtp`, `control`,
  `range` and `recvonly`. It bounds the size (64 KiB), the media sections (16) and the attributes (256).
  `ResolveControlUrl` resolves a `control` attribute against `Content-Base`, then `Content-Location`, then the request
  URL, and treats `*` as the aggregate URL.
- `DescribeRtpPayload` maps a media section to an `RtpPayloadFormat`: H.264 (`sprop-parameter-sets`,
  `packetization-mode`), H.265 (`sprop-vps`, `sprop-sps`, `sprop-pps`), MPEG-4 AAC in `AAC-hbr` mode
  (`sizelength`, `indexlength`, `indexdeltalength`, `config`) and MPEG-TS (payload type 33). Other encodings return
  nothing, and the client skips that media section.

### Authentication

`ChooseAuthChallenge` picks the strongest challenge from the `WWW-Authenticate` headers: Digest with SHA-256, then
Digest with MD5, then Basic. `RtspAuthenticator` answers with `Basic`, `MD5`, `MD5-sess`, `SHA-256` or `SHA-256-sess`
Digest (RFC 7616), including `qop=auth` with an incrementing nonce count. The hashes come from a `DigestHasher` that the port
sets in `RtspClientConfig::digest_hasher`; the component implements no hash itself and keeps depending on the standard
library only. The desktop port adapts its `CryptoProvider::ComputeHash` to it. The OpenSSL provider is tested against
the RFC and FIPS vectors, and the protocol tests use a fake hasher. A Digest challenge fails with
`RtspErrorKind::kUnauthorized` when the port sets no hasher or the hasher reports no hash, while Basic needs none. `RtspCredentials` has no printing or formatting members, and the client never copies the
password into an action, an error or a log line; only the computed `Authorization` header leaves it, as part of the
bytes to send. Integrators must not log those bytes. A `401` with a stale nonce is answered once more with the new
nonce. A second `401` with the same challenge fails with `RtspErrorKind::kUnauthorized`, as does a `401` with no
credentials.

### Session state machine

`RtspClient` runs `OPTIONS`, `DESCRIBE`, one `SETUP` per supported track, `PLAY`, keep-alives and `TEARDOWN`. The
caller gives it the control connection's bytes with `OnControlBytes`, the time with `OnTick`, and executes the actions
it returns, in order:

| Action | The caller must |
|--------|-----------------|
| `kSendControl` | write `control_bytes` to the control connection |
| `kBindUdp` | bind the RTP and RTCP sockets of the track in `tracks[0]` before it sends the next request |
| `kUnbindUdp` | close the sockets of `track` |
| `kTracksReady` | create a receiver per track from its `RtpPayloadFormat` |
| `kPlaying` | start reading media |
| `kMedia` | pass an interleaved `payload` to the track's receiver (`rtcp` selects RTP or RTCP) |
| `kTransportFallback` | note that UDP was abandoned |
| `kFailed`, `kClosed` | stop and report the error kind and RTSP status |

Details:

- `network.rtsp.transport` selects `auto`, `udp` or `tcp` through `RtspClientConfig::transport`. `auto` and `udp` ask
  for UDP when `client_port_base` is set (track *n* uses ports `base + 2n` and `base + 2n + 1`) and use interleaved TCP
  channels `2n` and `2n + 1` otherwise or when the transport is `tcp`.
- `auto` falls back to TCP in three cases: the server answers `461 Unsupported Transport`, the port cannot be bound
  (`OnUdpBindFailed`), and no UDP packet arrives within `network.rtsp.udp_fallback_timeout_ms` of `PLAY` (the caller
  reports the first packet with `OnUdpMedia`). The client tears the session down and runs `SETUP` again with
  interleaved channels. `udp` fails with `kTimeout` or `kUnsupportedTransport` instead.
- Keep-alives go out at half the session `timeout` (60 s when the server gives none) as `GET_PARAMETER` when
  `OPTIONS` lists it and as `OPTIONS` otherwise. A keep-alive that gets no answer is not an error.
- Server requests are answered `200 OK`, and a server `TEARDOWN` closes the client. A `3xx` answer to `DESCRIBE` is
  followed up to `max_redirects` times. Every request that gets no answer within `request_timeout_us` fails the
  session with `kTimeout`.
- `NextDeadlineUs` returns the earliest time that `OnTick` has work, so the caller needs no polling timer.

### Depacketisers and track receivers

`CreateDepacketiser` returns one depacketiser per payload format. Each turns RTP payloads into `DepacketisedUnit`s,
which hold NAL units (H.264, H.265), AAC frames or whole MPEG-TS packets, the RTP timestamp, a key-frame flag and two
loss flags: `discontinuity` (packets are missing before the unit) and `damaged` (the unit itself lost parts).

- H.264 handles single NAL units, single-time aggregation packets and FU-A; H.265 handles single NAL units, aggregation packets and
  fragmentation units. The other aggregation types and PACI are counted as unsupported. An access unit ends at the marker bit or when
  the timestamp changes. A fragmented NAL unit that lost a fragment is dropped.
- AAC reads the AU header section with the lengths from `fmtp`, splits several frames per packet (each later frame is
  1024 ticks after the one before) and reassembles one frame fragmented across packets.
- Units are capped at 16 MiB.

`RtpTrackReceiver` joins the jitter buffer, a depacketiser and `RtcpClockRecovery` for one track. `Poll` returns
`ReceivedUnit`s with `track_time_us` (RTP timestamp relative to the first unit, unwrapped across the 32-bit wrap) and,
once a sender report has arrived, `wall_clock_us`. Before the first sender report the track is unsynchronised
and `wall_clock_us` is empty. Because both tracks of a session use the same NTP clock, the provider aligns audio and
video by subtracting a common wall-clock base once every track reports one.

### Receiver reports

RFC 3550 asks every receiver to send RTCP receiver reports, and some servers and cameras end a session that sends
none. `RtpReceptionStatistics` keeps what a report block needs for one source, following the RFC's appendix A:

- Sequence numbers are validated as in A.1. A new source must send two packets in order before it counts, a jump of
  3000 or more is accepted only when the next packet confirms it, and a wrap adds a cycle to the extended highest
  sequence number.
- Cumulative loss is expected minus received, so duplicates can make it negative, and it is clamped to the signed
  24 bits of the block. Fraction lost covers only the packets since the previous block.
- Interarrival jitter is the A.8 estimator in RTP clock units, from each packet's arrival time and timestamp.
- `LSR` is the middle 32 bits of the latest sender report's NTP time from the same source, and `DLSR` is the time since
  it arrived, in units of 1/65536 seconds. Both are zero before the first sender report.

A packet from another SSRC restarts the statistics for the new source. `RtpTrackReceiver` feeds every accepted packet
and sender report into its statistics, and `ReceiverReportBlock` returns the block for the track, or nothing while the
source is still on probation. `SerialiseReceiverReport` writes a compound packet: one receiver report with up to 31
blocks, then the source description with a `CNAME` of up to 255 bytes, padded to a 32-bit boundary.
`RtcpReceiverIntervalUs` is the RFC 3550 section 6.3 interval for a receiver: the 5 second minimum (2.5 seconds
before the first report), stretched when 75 % of 5 % of the session bandwidth cannot carry a report from every
receiver, then randomised between half and one and a half times and divided by `e - 3/2`. The caller passes the
random value, so the result is deterministic in tests.

### Still open under #232

The desktop provider over interleaved TCP, which also sends the receiver reports on each track's RTCP channel, is
described in [RTSP sources](data-sources.md#rtsp-sources). Still open:

- UDP transport and the fallback to TCP, which need the provider to own a pair of UDP sockets per track, and the
  `network.rtsp.*` settings wiring. The desktop port registers the provider with TCP only, and Umbra plays it through
  `ElementaryStreamSource` ([data sources](data-sources.md#elementary-stream-sources-in-umbra)).
- RTSP 2.0, multicast `SETUP` answers, and the mediamtx integration, firewall fallback and A/V offset runs against
  real servers.

## Tests

`penumbra_protocol_test` covers packet parsing, every jitter-buffer rule above, the clock estimators, the RTSP
message parser, SDP, authentication against the RFC vectors, the client state machine (UDP, interleaved TCP, fallback,
Digest and Basic, redirects, keep-alives, errors), the depacketisers, the track receiver, the receiver report
statistics, layout and interval, and a seeded
simulation of 20 000 packets with 5 % loss, jitter, late bursts, duplicates and a sequence wrap. The simulation checks
that output is strictly ordered, that each `lost_before` equals the gap, and that the counters add up. The
`rtsp_message_fuzzer` target covers the RTSP parser, SDP, authentication challenges and the client, and
`rtp_depacketiser_fuzzer` covers the depacketisers.

## Open work

The RTMP, SRT and UDP providers are documented under [data sources](data-sources.md), including how a live stream reconnects.
A player event for each reconnect, reconnecting RTMP, the RTSP options and the log-redaction test for credentials and passphrases
remain under [#229](https://github.com/LuisAhumadaMartens/lux/issues/229) and its follow-ups.
