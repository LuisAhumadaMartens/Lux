# Network protocols

Lux plays more than HTTP. A source address picks its provider by scheme, and each scheme brings its own connection
rules. This guide lists the schemes, shows how to write each address, names the settings that tune them and says what
is not ready yet. HLS and DASH are covered in [HLS, DASH and live](live-streaming.md); the
[settings reference](../reference/settings/README.md) is the source of truth for every default quoted here.

## Choose a scheme

| Scheme | Carries | Desktop | Web |
|---|---|---|---|
| `http`, `https` | Files, HLS and DASH | Yes | Yes |
| `file` | A local file | Yes | No |
| `rtmp`, `rtmps` | FLV, play only | Yes | No |
| `rtsp` | H.264, HEVC and AAC over RTP | Yes, over UDP or interleaved over TCP | No |
| `srt` | MPEG-TS | Yes, in a build that links libsrt | No |
| `udp`, `rtp` | MPEG-TS, unicast or multicast | Yes | No |

Browsers expose no raw sockets, so the web build registers only `http` and `https`. The Android port registers `http`,
`https` and `file`, and has yet to register the live protocols. [Data sources](../architecture/data-sources.md)
documents each provider in full.

On iOS, iPadOS and tvOS, `rtmp`, `rtmps` and `srt` are unavailable. `rtsp` is unavailable over interleaved TCP,
unicast UDP and multicast UDP. `udp` and `rtp` are unavailable for both unicast and multicast. The Apple port
registers only its HTTP byte-stream provider. Shipping libsrt for Apple would also require review of the exact
version, features and target. See the [Apple protocol status](../compatibility.md#apple-network-protocols).

A source that is not HTTP cannot be sought: it has no length and no seekable range. The player keeps playing through
losses by marking a discontinuity, as [live protocol components](../architecture/live-protocol-sources.md) describes.

## Play from the command line

Every scheme above plays through the same entry point:

```sh
lux-cli rtmp://media.example.test/live/main
lux-cli rtsp://user:secret@camera.example.test/stream1
lux-cli 'srt://media.example.test:9000?latency=200&streamid=main'
lux-cli udp://@239.0.0.1:1234
```

The [lux-cli guide](lux-cli.md) explains the options and the evidence it records. The C++, web and Swift programs in
the platform guides take the same addresses as their source.

## Write the address

| Address | Meaning |
|---|---|
| `rtmp://host/app/stream` | Play `stream` from application `app` on port 1935. `rtmps://` uses TLS on port 443 |
| `rtmp://host:1936/app/a/b?token=1` | Another port. Everything after the application is the stream name, query included |
| `rtsp://host:8554/live/main` | An RTSP session. Path and query go to the server unchanged |
| `srt://host:9000` | Call a listening peer, the default |
| `srt://:9000?mode=listener` | Listen for one caller on every address |
| `srt://host:9000?mode=rendezvous` | Rendezvous with a peer that uses the same port |
| `udp://@239.0.0.1:1234` | Join a multicast group. The empty user information is VLC's listen marker |
| `udp://@:5004` | Bind a unicast port on every address |
| `rtp://@239.0.0.1:5004` | The same, with RTP in front of the transport stream |

Write an IPv6 host in brackets, as in `rtsp://[::1]/path`. Percent-encode any other character that RFC 3986 does not
allow in a URL; an address with a space or a control character is refused.

## Credentials

A credential never travels in an error message, a log line or the evidence a run records.

| Scheme | How to authenticate |
|---|---|
| `rtsp` | `user:pass@` in the address, or a credential the app supplies. Lux answers Basic and Digest challenges with MD5 or SHA-256. A credential from the app wins over the address |
| `srt` | The `passphrase` parameter, 10 to 79 bytes. Lux moves it out of the address into a credential before the provider sees it. Put either a passphrase or user information in the address, not both |
| `rtmp`, `rtmps` | There is no standard credential exchange. A request with a credential fails; put a token in the stream name's query, which nginx-rtmp and Wowza read |
| `udp`, `rtp` | None |

## Settings

The `network.*` settings give the defaults, and they apply at the next load. An `srt://` address can override the
SRT ones for one source. The desktop port options named in the data-sources page mirror these settings; the
settings store does not feed them to the providers yet, so set them through the port options when you embed the
desktop port.

| Setting | Default | Meaning |
|---|---|---|
| `network.rtmp.connect_timeout_ms` | 10000 | One budget for lookup, connect, TLS, handshake and `play` |
| `network.rtsp.transport` | `auto` | `auto` tries UDP and falls back to TCP, `udp` fails instead of falling back, `tcp` interleaves RTP on the RTSP connection |
| `network.rtsp.udp_fallback_timeout_ms` | 3000 | How long to wait for UDP media before falling back to TCP |
| `network.srt.mode` | `caller` | `caller`, `listener` or `rendezvous` |
| `network.srt.latency_ms` | 120 | Receive latency, in milliseconds and never microseconds |
| `network.srt.connect_timeout_ms` | 3000 | Connection timeout |
| `network.srt.pbkeylen` | 0 | Encryption key length: 0, 16, 24 or 32 bytes |
| `network.srt.streamid` | empty | The `SRTO_STREAMID` value, up to 512 bytes |
| `network.udp.multicast_interface` | empty | Interface name or address for the multicast join |
| `network.udp.multicast.source_filter` | empty | Comma-separated sender addresses for source-specific multicast |
| `network.udp.receive_buffer_bytes` | 2097152 | `SO_RCVBUF`; 64 KiB to 64 MiB |
| `network.protocol.jitter_buffer_ms` | 200 | How long to wait for a missing RTP packet before declaring it lost |
| `network.protocol.clock_recovery` | `auto` | Choose RTCP sender reports, then MPEG-TS programme clock references, or force one |

`network.protocol.reconnect.max_attempts` (5) and `network.protocol.reconnect.backoff_ms` (1000) set how often an `srt://`,
`udp://` or `rtp://` source reconnects after its stream fails, and how long it waits before the first attempt. The wait
doubles after every attempt, up to 60 seconds, and data from the new stream resets the count.
The defaults of the jitter buffer and the UDP receive buffer are provisional until the live-source measurements settle
them.

### Per-address options

An `srt://` address accepts `mode`, `latency` or `rcvlatency`, `conntimeo`, `pbkeylen`, `streamid` and `passphrase`. A
parameter that is not in this list, a parameter without a value and a parameter given twice are errors, and the error
names the setting to use instead. A `udp://` address accepts `interface`, `source` (comma-separated, repeatable) and
`buffer_size`, and refuses any other option. The query of an `http`, `https`, `rtsp` or `file` address belongs to the
server and is never read.

## Multicast and platform rules

- A multicast join needs a route on the interface you name or the system default. A bad address, a busy port or a
  missing interface fails the load at once and does not raise an event later.
- With a source filter, Lux asks the kernel for source-specific multicast and also drops datagrams from other senders
  itself, because not every kernel filters per socket.
- Apps on iOS and iPadOS need the `com.apple.developer.networking.multicast` entitlement for multicast.
  On those platforms, local network privacy also applies to LAN unicast. See the
  [Apple protocol status](../compatibility.md#apple-network-protocols) for the tvOS status and platform references.
  Android needs a `MulticastLock` during multicast playback.
- RTMP and RTSP open their connection with the same libcurl stack as HTTP. TLS for `rtmps` checks the certificate chain
  and the host name, there is no switch that turns the check off and proxy environment variables are ignored.

## What happens when the network misbehaves

- **Lost or reordered datagrams.** The jitter buffer restores order inside `network.protocol.jitter_buffer_ms`. A gap
  that stays open becomes a discontinuity, so the pipeline resynchronises and keeps playing. The jitter buffer counts
  the received, reordered, duplicate, late and lost packets.
- **Errors.** A refused connection, a missing stream and a rejected credential arrive as the source errors in the
  [error catalogue](../reference/error-catalogue.md): `SourceNotFound` for a missing stream, `SourceAccessDenied` for a
  refused credential, `NetworkTimeout` for a deadline and `SourceReadFailed` for the rest. The
  [troubleshooting guide](troubleshooting.md) shows how to read them.
- **Back-pressure.** `Pause` stops reading. RTMP and RTSP over TCP rely on TCP to slow the server, UDP, SRT and RTSP over
  UDP drop what arrives while paused, and memory stays bounded in every case.
- **Link health.** For SRT, `Statistics(true)` reports the round-trip time, the negotiated latency and the packets
  received, lost, retransmitted and dropped since the stream connected, as the `transport_*` unstable debug values.
  Other schemes report none yet.

## Not ready yet

- The settings store does not feed the provider options on the desktop port, as above.
- RTSP 2.0 and multicast `SETUP` answers, and an acceptance run of RTSP against mediamtx.
- Acceptance runs of SRT against `srt-live-transmit` and mediamtx under packet loss, and the SRT figures in the C ABI
  and the statistics overlay. The C++ player already reports them through `Statistics(true)`.
- The Android and Apple providers, and the Windows desktop port.

Issues [#230](https://github.com/LuisAhumadaMartens/Lux/issues/230) (SRT),
[#231](https://github.com/LuisAhumadaMartens/Lux/issues/231) (RTMP),
[#232](https://github.com/LuisAhumadaMartens/Lux/issues/232) (RTSP) and
[#233](https://github.com/LuisAhumadaMartens/Lux/issues/233) (UDP and RTP) track them.
