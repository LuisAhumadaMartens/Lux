# ``LuxConsumer/LuxHTTPResponse/init(status:headers:finalURL:networkProtocol:isBuffered:)``

Creates a response head. Set `isBuffered` when the stack holds the whole body before it delivers it, so that the
player measures the link over the whole request.
