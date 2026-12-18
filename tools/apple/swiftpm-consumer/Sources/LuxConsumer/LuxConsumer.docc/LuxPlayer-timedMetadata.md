# ``LuxConsumer/LuxPlayer/timedMetadata``

A new stream of the `emsg` boxes and ID3 tags in the media, each delivered when playback reaches its time, so an ad integration can hand them to its provider. The player collects them only while a stream is open, and a seek or a new source drops those it skipped.
