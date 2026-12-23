# ``LuxConsumer/LuxPlayer/setVideoOutput(_:)``

Shows the picture inside a layer that your app owns. The player adds its video layer under the layer's own
sublayers, keeps it the size of the layer's bounds and keeps it there across sources. Pass `nil` to detach.

The player holds the layer until you detach it, pass another one, or close the player. In SwiftUI, use
`LuxVideoView` from `LuxPlayerUI` instead of calling this directly.
