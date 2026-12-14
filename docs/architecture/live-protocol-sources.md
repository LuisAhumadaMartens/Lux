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

`penumbra_desktop_rtmp_test` runs the desktop provider against the same fake server over loopback TCP, and over TLS with
a certificate that the test generates: full playback compared byte for byte with the expected FLV, a missing stream,
a connection that closes early, a refused connection, a silent server and the connect timeout, cancellation, pausing,
a trusted certificate, an untrusted one, a certificate for another name and one for an IP address.

## Open work

The RTMP provider is documented under [data sources](data-sources.md#rtmp-sources). The other providers, the wiring of
`network.protocol.*` and `network.rtmp.*` settings into them, and the log-redaction test for credentials and passphrases
remain under [#229](https://github.com/LuisAhumadaMartens/lux/issues/229) and its follow-ups.
