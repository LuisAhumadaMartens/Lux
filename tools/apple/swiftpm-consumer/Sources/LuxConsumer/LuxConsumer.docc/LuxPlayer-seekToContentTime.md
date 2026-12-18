# ``LuxConsumer/LuxPlayer/seekToContentTime(_:)``

Seeks to a content time in seconds, such as a stored resume position, landing after any ad break that sits there. Returns `false` when the player refuses the seek, for example during a break that restricts skipping, and throws for a time that is not finite.
