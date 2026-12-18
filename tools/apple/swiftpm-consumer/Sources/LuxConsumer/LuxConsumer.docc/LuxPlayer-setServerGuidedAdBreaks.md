# ``LuxConsumer/LuxPlayer/setServerGuidedAdBreaks(_:)``

Replaces the ad breaks of the current source with interstitial breaks that the player inserts between content segments, and returns whether the player accepted them. The current time then runs across the breaks while the content time stays on the content. A rejected list, for example one with non-finite times or a negative resume offset, keeps the previous breaks. An empty list clears them, and loading a new source clears them too.
