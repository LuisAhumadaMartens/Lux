# ``LuxConsumer/LuxPictureInPicture``

Picture in Picture for the video layer that a player keeps inside your layer. The window's play, pause and skip
controls drive the player. It follows ``LuxSettings/uiPipEnabled`` and ``LuxSettings/uiPipAutoEnter``, and it does not
start during an ad break.

Your app has to declare the `audio` background mode, and needs a device that supports Picture in Picture. Captions
that you draw over the video are not part of the window.
