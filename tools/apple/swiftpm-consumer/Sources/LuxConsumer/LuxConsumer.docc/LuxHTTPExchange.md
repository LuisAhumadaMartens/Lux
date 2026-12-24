# ``LuxConsumer/LuxHTTPExchange``

Delivers the response of one request. Call `respond(_:)` once, then `receive(_:)` for each piece of the body as it
arrives, then `finish()`, or `fail(_:)` at any point, and deliver them in that order. Each method throws
`LuxError.invalidHandle` after the request has ended, for example because the player cancelled it; stop the load
then.
