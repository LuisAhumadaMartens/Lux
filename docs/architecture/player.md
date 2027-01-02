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
once a complete sample has been read from it. Damage before the end of the input, such as a sample that the index
says is larger than any sample can be, is treated in the same way: the playable part ends at the last complete
sample before it. The source raises one `MediaCorrupt` error with severity `kDegraded`, which the application
receives as a `warning` event, then ends every track after the complete samples and states the end of the last one
as the duration. The warning's context gives `playable_duration_ms` and, when the original duration is known,
`original_duration_ms`. An app can use those values to explain that the file is incomplete.
The duration and the `seekable` range stop at the playable end even if the file's index later reports a longer
duration. A seek at or past the playable end lands there and ends every track without reading or decoding any more
samples. A seek back before it plays again as usual. Before the cut is known, a seek whose access point starts past
the size that the data source reports resolves to the last access point that starts inside it, so it does not ask
for bytes past the end of the file.
Before the demuxer has supplied either an access point or its first sample, a seek on a seekable input
continues the initial read under the new seek ticket. This lets the demuxer scan the available clusters when
trailing WebM or Matroska cues are missing. The port receives samples from the start so it can decode forward
to the requested position. If the input ends early, the shorter duration clamps the seek to the playable end.
When a seek lands on an access point whose sample is incomplete or damaged and no complete sample follows, the source
steps back one access point at a time, keeping the seek's ticket, until a complete sample plays. The seek then ends
at the playable end with the one warning instead of an error. The failure stays fatal when no sample is complete
and when the input stops short of the size that the data source reports, which is a broken transfer and not a
short file. Packed audio opens only once it has read enough frames to estimate a duration, so a short file with
fewer frames than that still fails.

The source router, which resolves the URL and detects its type before it picks a
source, also keeps the detail that a failure carries. Bytes that match no known
type are `SourceTypeUnsupported` (3002). A URL that cannot be resolved, because
it is malformed or its scheme has no provider, fails as soon as the source is
selected, whatever `preload` says, with the resolver's code.

The desktop port registers `file`, `http` and `https` byte streams and exposes
its HTTP transport to adaptive segment fetching. Headless playback uses the
same source and decode path as windowed playback, with null video and discarded
audio output.

## Offering several versions of a programme

The current interface accepts one URL per load. An application that already knows the usable version can pass
it to `set_src()`. The proposed ordered-source API lets the app supply several URLs for the same content time
and read the URL that the engine selects. Its C++ and C signatures, the selection rules and SDK delivery order
are in [ADR-0108](../adr/0108-select-ordered-content-sources-within-one-load.md).

An ad offer with its own URL uses that URL. If the offered model is unavailable, `ads.unsupported_model` can
allow a clean fallback through the ordinary sources. An open failure of the offer URL follows media recovery.
The output and ad decisions become public when the winning source reaches usable metadata.
