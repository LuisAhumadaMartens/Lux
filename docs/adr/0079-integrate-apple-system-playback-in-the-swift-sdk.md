# 0079 — Integrate Apple system playback in the Swift SDK, over the public player API

- **Status:** Accepted
- **Date:** 2026-12-23
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #212

## Context

[#212](https://github.com/LuisAhumadaMartens/Lux/issues/212) asks for Picture in Picture, AirPlay and Now Playing on
iOS, iPadOS and tvOS. A first pass built the decisions as C++ classes inside `penumbra/apple`, behind a small
transport interface that nothing implemented. No public API reached them, so no app could use them.

Reaching them from there needs more than a transport. The lock screen and the Picture in Picture window need element
state that Umbra owns, not the port: `paused`, the seekable window, a live duration, the current ad break and the
`ui.*` settings. They send back requests that must run the HTML algorithms, so `play` and `pause` events and pending
`play()` promises stay right.

## Decision drivers

- One owner of the element state.
- The port contract ([ADR-0016](0016-penumbra-port-contract.md)) stays about what the engine needs from a platform,
  not about what an application shows the user.
- One implementation for the sample-buffer path and the `AVPlayer` path
  ([ADR-0045](0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md)).
- [ADR-0023](0023-public-api-surface-and-media-error.md) already files these as platform adapters on Apple platforms,
  beside the optional Media3 module on Android.
- An app decides whether it takes part in system playback, and supplies the title and artwork.

## Considered options

1. **Adapters in the Swift SDK over the public `LuxPlayer` API.**
2. **Wire the C++ classes through the port contract and the C ABI.** Umbra would push element state to the port, the
   port would call back to play, pause and seek, and the C ABI would grow entry points for metadata and Picture in
   Picture.
3. **Expose the C++ classes to Swift through Apple-only C entry points**, with a callback table for the transport.

## Decision

Chosen option: **1.** There is no port contract change and no new C ABI.

- `LuxNowPlaying` publishes the item to `MPNowPlayingInfoCenter` and serves `MPRemoteCommandCenter`.
- `LuxPictureInPicture` drives `AVPictureInPictureController` for the video layer that the player keeps inside the
  layer the app gave to `setVideoOutput(_:)`: an `AVSampleBufferDisplayLayer` on the sample-buffer path, or an
  `AVPlayerLayer` on the `AVPlayer` path.
- `LuxRoutePickerView` and the `LuxUIModel` wiring live in `LuxPlayerUI`.
- Both adapters read the existing `ui.*` settings from the player, so one configuration covers every platform.
- The unused C++ classes in `penumbra/apple` are removed.

The Apple port therefore promises one thing to the SDK: while a player shows its picture in an app layer, its video
layer is a direct sublayer of that layer, of one of the two classes above. The package's playback tests hold it to
that.

## Consequences

**Positive**

- Remote commands run the same calls as the app's own buttons, so events and promises behave the same.
- The `AVPlayer` capability is covered without a second implementation.
- The decisions are tested with XCTest on the simulators the SDK ships for.

**Negative / costs**

- An app that uses the C ABI directly, without the Swift package, gets no system integration and has to write its own.
- The video layer's place in the app layer is now something the SDK depends on.
- An app has to create the adapters. Nothing appears on the lock screen by itself.

**Follow-ups**

- #215 wires the adapters into the sample apps.
- Caption mirroring into the Picture in Picture window stays open.
- Device checks for automatic entry, remote commands, headphones and AirPlay need the maintainer's hardware.

## Pros and cons of the options

### Adapters in the Swift SDK
- Good, because no new contract or ABI is needed and element state stays where it is.
- Bad, because C and Objective-C hosts are left out.

### Through the port and the C ABI
- Good, because every C ABI host would benefit.
- Bad, because it duplicates element state in the port, adds a second route for commands and grows the contract for
  something only Apple needs.

### Apple-only C entry points
- Good, because the existing C++ and its tests would be kept.
- Bad, because a callback table and state structures are more public surface than the logic they carry.
