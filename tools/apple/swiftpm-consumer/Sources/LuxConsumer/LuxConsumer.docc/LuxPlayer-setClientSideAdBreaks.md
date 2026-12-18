# ``LuxConsumer/LuxPlayer/setClientSideAdBreaks(_:)``

Replaces the ad breaks of the current source with breaks that the app plays itself in its own ad player, and returns whether the player accepted them. The content timeline is unchanged. A rejected list, for example one with a repeated identifier or a negative time, keeps the previous breaks. An empty list clears them.
