# ``LuxConsumer/LuxPlayer/play()``

Requests playback and returns once playback has started.

The call throws ``LuxPlayError`` when the player rejects the request, for example because ``pause()`` or a new load came first. Cancelling the waiting task throws `CancellationError` and leaves the request in place. ``close()`` rejects every pending request as aborted.
