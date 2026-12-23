# ``LuxConsumer/LuxPlayer/load(_:)``

Sets the source and returns once its metadata is loaded.

The call returns when `readyState` leaves `HAVE_NOTHING`, so `duration`, the video size and the tracks of the source can be read. With `setPreload(.none)` the player does not fetch until ``play()``, so the call returns as soon as the load is suspended and no metadata is available yet.

The call throws ``LuxMediaError`` with the player's `MediaError` code and message when the source fails to load. It throws one with code 1, `MEDIA_ERR_ABORTED`, when ``setSource(_:)``, ``load()``, another `load(_:)` or ``close()`` replaces the load before its metadata arrives.

Cancelling the waiting task throws `CancellationError` and leaves the load running.
