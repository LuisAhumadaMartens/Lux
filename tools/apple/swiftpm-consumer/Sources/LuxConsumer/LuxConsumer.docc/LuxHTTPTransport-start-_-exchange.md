# ``LuxConsumer/LuxHTTPTransport/start(_:exchange:)``

Starts one load and returns a task for it. The player may call this on any thread. It must return without blocking
and must not call the player. Answer through `exchange`, from any thread.
