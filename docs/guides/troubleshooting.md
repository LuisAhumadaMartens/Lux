# Troubleshooting

This guide shows how to find out why a stream does not play. The route is the same on every platform: read the error
code, turn on logging, record evidence, then narrow the problem down with settings. It uses `lux-cli`, because any
failure you can reproduce there is a failure of the engine and not of your integration. See
[play from the command line](lux-cli.md) for how to build it.

## Read the error

A playback failure raises an `error` event. `Player::error()` returns a `MediaError` with one of the four
`HTMLMediaElement` codes (aborted, network, decode, source not supported) and a message that names the Lux catalogue
code, for example `LUX-1006`. The first digit of the number is the category: 1 network, 2 manifest, 3 demux, 4 decode
and 5 DRM. [The error catalogue](../reference/error-catalogue.md) lists every code with its severity, whether a retry
makes sense and the `MediaError` it maps to. The codes you meet most often are these:

| Code | Name | What to check |
|---|---|---|
| `LUX-1001` | NetworkTimeout | The connect or idle-read timeout fired: `network.http.connect_timeout_ms` and `network.http.read_timeout_ms` |
| `LUX-1002` | NetworkAccessDenied | The server answered 401 or 403; check credentials and token expiry |
| `LUX-1003` | NetworkRequestFailed | A request failed after every retry; the context holds the redacted URL, status and attempts |
| `LUX-1006` | SourceNotFound | The address answers 404 or 410, or the file does not exist |
| `LUX-1009` | SourceReadFailed | Reading failed, including a TLS rejection of a certificate you have not trusted; try `--ca-bundle` |
| `LUX-3002` | SourceTypeUnsupported | The bytes match no container or manifest Lux reads; `source.type_hint` names the type when detection cannot |
| `LUX-2001` | ManifestInvalid | The playlist or manifest does not parse; `hls.parser.strict` makes HLS parsing stricter |
| `LUX-3001` | MediaCorrupt | The media is truncated or damaged |
| `LUX-4001` | CodecUnsupported | No decoder on this device handles the codec |

A transient failure is retried before it becomes an error. [Error recovery](../architecture/error-recovery.md)
describes the ladder: retries with backoff (`network.retry.*`), failover to another source of the same rendition,
exclusion of a rendition for `abr.rendition_exclusion_ms`, and only then a fatal error. A `404` or `410` is never
retried.

The `lux-cli` exit status gives the category before you read any text: 11 to 14 are the four `MediaError` codes in
order. Errors and logs never contain a full URL, a credential or a DRM value. A URL shrinks to an origin and a
per-playback digest, so a log you paste into an issue is safe to share.

## Turn on logging and tracing

```sh
lux-cli --headless --log-level debug --trace player,buffer,net stream.m3u8
```

`--log-level` is one of `verbose`, `debug`, `info`, `warning` or `error`. `--trace` takes categories from the shared
vocabulary: `net`, `manifest`, `abr`, `buffer`, `demux`, `decode`, `render`, `audio`, `text`, `ads`, `drm`,
`settings`, `player` and `port`. In your own program, the same filters are the `observability.log.level`,
`observability.log.categories` and `observability.trace.categories` settings. A release build can compile out the
lowest levels; [logging and trace instrumentation](../architecture/observability.md) explains the floor.

## Record evidence

The evidence log is one JSON line per record: Umbra's `media_event` and `seek` records, whatever the port records and,
for a live stream, the latency lines described in [HLS, DASH and live](live-streaming.md). It holds no URL, so you can attach it to a bug report.

```sh
lux-cli --headless --evidence run.jsonl --stats stream.m3u8
python3 tools/evidence/check.py --log run.jsonl --expect clip.expect.json
```

The checker reports which rule failed and where, for example an out-of-order frame or a `waiting` event after
playback started. [Playback evidence](../architecture/playback-evidence.md) documents the format and the rules. For a
bug that needs a sequence of seeks or track changes, a `--scenario` file replays the same steps every time; the same
page describes its format.

## Narrow it down

- **Does it play headlessly?** `--headless` removes the window and the audio device. A stream that plays headlessly
  and not in a window points at a presenter or a device.
- **Does it play on another source?** A local file, one progressive file and one rendition of the ladder separate a
  container problem from an adaptive one.
- **Is it the network?** Compare with `curl -I <address>`. A server that answers `text/plain` for a playlist is fine, but
  an `https` page cannot load `http` media in a browser, and a cross-origin server must allow CORS; the
  [web demo](../apps/web-demo.md) lists the details.
- **Is it a setting?** Reset to the defaults by dropping every `--set`, then add them back one at a time.
  `lux-cli --list-settings` prints the defaults.
- **Is it the device?** [Compatibility](../compatibility.md) lists what each platform supports. An unsupported codec
  fails with `LUX-4001` and a decoder that refuses a stream can raise the degraded `LUX-4002` while the player falls back to another decoder.

## Report it

Open an issue with the command line, the catalogue code, the log at `--log-level debug`, the evidence log, and the
output of `lux-cli --version`. Do not add media you have no right to share; a failing HLS playlist with its segment
URLs removed is usually enough.
