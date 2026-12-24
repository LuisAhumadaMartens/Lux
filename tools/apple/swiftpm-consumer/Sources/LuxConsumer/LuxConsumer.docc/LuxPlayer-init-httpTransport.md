# ``LuxConsumer/LuxPlayer/init(httpTransport:)``

Creates a player that loads over the application's own network stack. The player keeps the transport until it is
closed. Throws `LuxError.unsupported` when the build links no platform port.
