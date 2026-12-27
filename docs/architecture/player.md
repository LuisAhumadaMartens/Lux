# Player source routing

`umbra::player::Player::Create` assembles the default port, the source scheme
registry and the source resolver. `set_src()` selects a byte stream from the
port's registered providers. The URL resolver removes user information and
records credentials before the source reads any bytes.

The source type detector reads the beginning of the response through the same
buffered reader used by the demuxer. HLS and DASH manifests are parsed into a
presentation and passed to `AdaptiveSource`. Other supported types use
`ProgressiveSource`, which creates a demuxer from the progressive demuxer
registry.

`ProgressiveSource` pumps the demuxer asynchronously. It reads at requested
byte offsets, including tail seeks for an MP4 whose `moov` box follows its
media data. The demuxer's seek map supplies duration and seek points. Samples
are delivered to the playback state machine with their demuxed track ids, and
end of stream is reported after queued samples have been consumed.

A container need not state its duration: fragmented MP4 without `mehd` or
`sidx` and live-muxed WebM do not. The duration is then unknown until the input
ends, when `ProgressiveSource` reports the furthest point any sample reached,
which fires `durationchange`. A source that can seek gains a seekable range at
the same moment.

A failure of a read or of the demuxer ends a `ProgressiveSource`: it closes its
reader and its data source and retries nothing. It therefore always reports the
failure as fatal, through `OnOpenFailed` before the source has opened and
through `OnSourceError` afterwards, whatever severity the error catalogue gives
that code. The playback state machine acts only on a fatal source error and
keeps playing through any other, so a lesser severity from a source that has
already stopped would leave playback waiting for samples that never come. The
detail keeps the catalogue code that the failed status carries, for example
`NetworkTimeout` (1001) from the data source. A status without a detail is
`MediaCorrupt` (3001) when its canonical code is `DataLoss`, `InvalidArgument`
or `FailedPrecondition`, as for damaged bytes, `CodecUnsupported` (4001) when
it is `Unimplemented`, as for a file with no track that Lux can read, and
`SourceReadFailed` (1009) otherwise.

A short file, one that ends part way through a box, element or frame, such as an interrupted download, is not fatal
once a complete sample has been read from it. The source raises one `MediaCorrupt` error with severity `kDegraded`,
which the application receives as a `warning` event, then ends every track after the complete samples and states the
end of the last one as the duration. The warning's context gives `original_duration_ms`, the duration that the file
declares, and `playable_duration_ms`, the end of its complete samples, so that an app can say that the file is
incomplete. From then on the end of the complete samples is the playable end: the duration and the `seekable` range
stop there, a later duration from the file's index does not extend them, and a seek at or past it lands on it and ends
every track without reading or decoding anything beyond it. A seek back before it plays again as usual. The failure
stays fatal when no sample is
complete, when the bytes that are damaged come before the end of the input, and when the input stops short of the size
that the data source reports, which is a broken transfer and not a short file. Packed audio opens only once it has
read enough frames to estimate a duration, so a short file with fewer frames than that still fails.

The source router, which resolves the URL and detects its type before it picks a
source, also keeps the detail that a failure carries. Bytes that match no known
type are `SourceTypeUnsupported` (3002). A URL that cannot be resolved, because
it is malformed or its scheme has no provider, fails as soon as the source is
selected, whatever `preload` says, with the resolver's code.

The desktop port registers `file`, `http` and `https` byte streams and exposes
its HTTP transport to adaptive segment fetching. Headless playback uses the
same source and decode path as windowed playback, with null video and discarded
audio output.
