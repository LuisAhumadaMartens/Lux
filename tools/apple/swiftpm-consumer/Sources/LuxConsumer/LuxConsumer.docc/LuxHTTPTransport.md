# ``LuxConsumer/LuxHTTPTransport``

An application's own network stack. A player created with `LuxPlayer.init(httpTransport:)` loads every HTTP and
HTTPS resource through it: manifests, media, licences and text tracks. The stack follows redirects, checks
certificates and applies its own cookie and proxy rules. The player does not use `AVPlayer` for such a player,
because AVFoundation loads with its own stack.
