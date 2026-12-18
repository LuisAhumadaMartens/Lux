# ``LuxConsumer/LuxPlayer/reportClientSideAdBreak(_:at:)``

Tells the player that the app is playing the client-side break with the given identifier, at the given time in seconds into the break, so that ``LuxPlayer/currentAdBreak`` and ``LuxPlayer/currentAdBreakTime`` report it. Returns false for an unknown identifier or a time that is negative or not finite.
