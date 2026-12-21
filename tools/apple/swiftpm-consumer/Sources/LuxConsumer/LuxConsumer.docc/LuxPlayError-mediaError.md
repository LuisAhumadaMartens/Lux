# ``LuxConsumer/LuxPlayError/mediaError``

The media error behind the rejection, absent when the request was rejected without one.

Its code classifies the cause. When the network fails before the metadata arrives, this error carries the network code, while ``LuxPlayer/mediaError()`` reports that the source is not supported, as the `error` attribute of a media element does.
