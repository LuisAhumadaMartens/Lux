# ``LuxConsumer/LuxPlayer/play()``

Requests playback and returns once playback has started.

The call throws ``LuxPlayError`` when the player rejects the request, for example because ``pause()`` or a new load came first. If a fatal media error prevents playback from starting, the reason is ``LuxPlayErrorReason/notSupported`` and the error carries the original media code and message. A new call on the failed resource also throws.

Cancelling the waiting task throws `CancellationError` and leaves the request in place. ``close()`` delivers queued play outcomes before aborting any remaining waits.
