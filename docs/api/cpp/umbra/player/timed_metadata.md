\file umbra/player/timed_metadata.h
Timed metadata carried in the media.

The demuxers find `emsg` boxes in fragmented MP4 and ID3 tags in MPEG-TS, packed audio and fragmented MP4, and the
player hands each one to Player::AddTimedMetadataListener() listeners with its stream time. An ad integration, such as
an IMA DAI stream manager or the `TimedMetadataRouter`, decides when each one is due. This is an experimental extension
with no HTML counterpart.

\enum umbra::player::TimedMetadataKind
Where an item of timed metadata came from.

\var umbra::player::TimedMetadataKind::kEmsg
An `emsg` box from fragmented MP4, as DASH and CMAF event streams carry it.

\var umbra::player::TimedMetadataKind::kId3
An ID3 tag, either from an ID3 stream in MPEG-TS or packed audio, or from an `emsg` box with the AOM ID3 scheme.

\struct umbra::player::TimedMetadata
One item of timed metadata, as Player::AddTimedMetadataListener() listeners receive it.

\var umbra::player::TimedMetadata::kind
Where the item came from.

\var umbra::player::TimedMetadata::scheme
The `scheme_id_uri` of an `emsg` box, or the AOM ID3 scheme for ID3 in an `emsg` box. Empty for an ID3 tag from
MPEG-TS or packed audio.

\var umbra::player::TimedMetadata::value
The `value` of an `emsg` box. Empty for an ID3 tag from MPEG-TS or packed audio.

\var umbra::player::TimedMetadata::id
The `id` of an `emsg` box, which identifies repeats of the same event. 0 for an ID3 tag from MPEG-TS or packed audio.

\var umbra::player::TimedMetadata::start_time
The time at which the item applies, in seconds on the stream timeline, which is the time `currentTime` reports for a
stream with no ad breaks or with stitched breaks.

\var umbra::player::TimedMetadata::duration
How long the item applies, in seconds, or NaN when the media gives no duration.

\var umbra::player::TimedMetadata::payload
The bytes of the `emsg` message or of the whole ID3 tag.

\var umbra::player::kMaxPendingTimedMetadata
The most items that wait for playback to reach their time. When more arrive, the item with the latest time is
dropped.
