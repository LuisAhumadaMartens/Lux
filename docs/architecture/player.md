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
or `FailedPrecondition`, as for a truncated file, `CodecUnsupported` (4001) when
it is `Unimplemented`, as for a file with no track that Lux can read, and
`SourceReadFailed` (1009) otherwise.

One failure waits. A file that stops short of the media it describes, such as a half downloaded MP4 or Matroska
file, is only found to be short when the source has read past the last whole sample, which is usually long before
playback gets there. When the input has ended, at least one sample has been read since the source opened or last
sought, and the demuxer then reports `DataLoss`, the source gives the fatal detail to
`SampleSink::OnEndOfMediaError` and ends its tracks. The playback state machine plays what it has and raises the
error where it would otherwise have fired `ended`, even when `loop` is set. A seek drops the pending error, and the
source reports it again if it reaches the short end again. A seek that lands beyond the last whole sample fails at
once, as does any other demuxer failure.

The source router, which resolves the URL and detects its type before it picks a
source, also keeps the detail that a failure carries. Bytes that match no known
type are `SourceTypeUnsupported` (3002). A URL that cannot be resolved, because
it is malformed or its scheme has no provider, fails as soon as the source is
selected, whatever `preload` says, with the resolver's code.

The desktop port registers `file`, `http` and `https` byte streams and exposes
its HTTP transport to adaptive segment fetching. Headless playback uses the
same source and decode path as windowed playback, with null video and discarded
audio output.
