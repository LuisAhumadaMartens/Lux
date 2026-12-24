# ``LuxConsumer/LuxPlayerState``

The values of a ``LuxPlayer``, tracked by Observation.

## Overview

A SwiftUI view that reads a property from ``LuxPlayer/state`` updates when that property changes, and not when other properties change.

The player brings the state up to date when a call on it changes a value, and when it delivers engine events. ``currentTime`` therefore moves at the rate of the `timeupdate` event, which the `player.events.timeupdate_interval_ms` setting controls. Read ``LuxPlayer/currentTime`` to sample the position at any moment.

Changes made through the handle below this wrapper appear after the player delivers the events they raise.

``LuxPlayer/close()`` returns every property to its value for an empty media element. Releasing the player without closing it leaves the last values.
