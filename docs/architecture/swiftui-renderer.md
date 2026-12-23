# SwiftUI renderer

The SwiftUI renderer is the Apple projection of the headless UI state machine, as
[ADR-0007](../adr/0007-ui-architecture.md) and [ADR-0051](../adr/0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md)
describe. It runs no behaviour of its own: every tap, drag and key becomes an intent, and every pixel it draws comes
from a section of the view model that the C ABI projects. The [UI projection](ui-projection.md) page defines those
sections and the effects; this page covers how the Swift package consumes them.

**Package and product names may change before 1.0.0.** The code lives in the `LuxPlayerUI` product of the
`LuxConsumer` packaging harness and is not a released SDK.

## Layers

| Layer | Type | Role |
| --- | --- | --- |
| Binding | `LuxUI` | Wraps the `lux_ui_*` entry points for one `LuxPlayer`. It is main-actor confined, throws `LuxError`, and offers a `frames` stream plus synchronous observers. |
| Intents | `LuxUIIntent` | A typed factory over the C ABI intent constants, for example `.seek(steps:)` and `.scrubMove(fraction:)`. Operands cannot be mixed up because each intent takes only its own. |
| View model | `LuxUIViewModel` and the section structs | Decodes the six JSON sections (`controls`, `menu`, `seek_bar`, `focus`, `announcements`, `modes`) into value types. |
| Model | `LuxUIModel` | An `@Observable` model that reloads only the sections whose version changed and forwards host effects to one handler. |
| Messages | `LuxUIMessages` | Resolves catalogue keys and arguments to text for the user's locale. |
| Views | `LuxPlayerControls` | The SwiftUI control overlay, error panel, spinner and settings menu. |
| Video | `LuxVideoView`, `LuxVideoUIView` | The picture. The view hands its layer to `LuxPlayer.setVideoOutput(_:)`, and the Apple port keeps the video layer inside it at its size. |

`LuxPlayer` gives the binding two package-level hooks, the raw handle and a drain observer. The notify hook that the
player already uses to schedule `drainEvents()` also wakes the UI driver, so no second callback exists. A frame is
taken at most once for each wake-up. Taking a frame by hand while a model is attached steals its changes, so a host
that uses `LuxUIModel` does not call `takeFrame()` itself.

## Effects and presentation

The machine requests, and the platform performs, as [ADR-0040](../adr/0040-fullscreen-and-picture-in-picture.md)
says. `LuxUIModel.effectHandler` receives each host effect in order. A `requestPresentation` effect asks the app to
enter or leave fullscreen or Picture in Picture. The app performs the change, then calls
`LuxUIModel.notifyPresentation(_:)` with the mode that actually took effect, which can differ from the request.
`customAction`, `menuChoice`, `skipAd`, `setCaptionMirroring`, `adClickThrough`, `adPause` and `adResume` follow the same path.

## Taps

On iPhone and iPad, `LuxPlayerControls` covers the player with a surface under the controls. A tap on it sends
`toggleControls`, so the machine shows the hidden controls or hides visible ones. A host adds no gesture of its own.
The [Apple sample app](../../antumbra/apps/apple-sample/README.md) tests that a tap brings the controls back after
they hide.

## Styling

Colours, spacing, radii and target sizes come from the generated `DesignTokens` for the current context. The context
follows the SwiftUI environment: the colour scheme, the contrast setting and Reduce Motion. A host passes
`DesignTokens.Overrides` to restyle the overlay at run time, which is the same path the web renderer takes.
The control bar sits on the media scrim, which is dark in both appearances, so the bar always resolves the dark
tokens. The error panel and the menu sit on the elevated surface and follow the appearance.

Controls scale with Dynamic Type through `ScaledMetric` and keep at least the `target.minimum` token as their hit
size. Icons come from `LuxIcons.bundle` through `LuxUIIcons`; without the bundle a control falls back to its text
label, so a missing bundle degrades the look and never the function.

## Messages

Text never crosses the C ABI. The view model carries catalogue keys and arguments, and `LuxUIMessages` formats them
with the generated `UiStringCatalogue`. The formatter implements the part of ICU MessageFormat the catalogue uses:
plain arguments, `plural` with `#` and exact `=n` selectors, and `select`. Plural rules exist for English and Russian;
every other language uses the `other` branch until its rules are added. A locale without a catalogue entry falls back
to English. The binding takes its default layout direction from the current locale, even when the catalogue falls back.
A host can set `rightToLeft` explicitly when creating `LuxUI`.

## Accessibility

- Every control has a label from the catalogue, the button trait, and the selected trait while it is pressed.
- The seek bar and the volume bar are adjustable: VoiceOver increment and decrement send `seek(steps:)` and
  `volume(steps:)`. Their value is the machine's `value_text`.
- New announcements post an `AccessibilityNotification.Announcement`, assertive ones at high priority.
- Menus follow `modes.rtl`. The control bar follows `modes.control_bar_rtl`, including the leading edge of
  the played range and the direction of a drag on either slider. Playback glyphs keep their conventional
  orientation, including play, rewind, fast-forward and skip ad.
- tvOS has no drag gesture, so the seek bar there is operated through the focus engine and the Siri Remote, described under [tvOS focus and the Siri Remote](#tvos-focus-and-the-siri-remote).

## tvOS focus and the Siri Remote

`LuxRemoteController` turns remote events into intents for the machine, so the focus order and the Back behaviour stay
in the headless UI and match the D-pad model on Google TV.

- Every visible, enabled and focusable control is `focusable`. The control bar is a `focusSection()`, and a
  `@FocusState` mirrors `focus.target` in both directions: the machine's choice moves the system focus, and a focus
  change from the focus engine is sent back as `focus(controlID:)`. Controls that are hidden or disabled never take
  focus.
- When the overlay appears with nothing focused, `focusChrome` puts focus on the machine's default control, which is
  play/pause.
- While the overlay is hidden, a full-screen remote surface takes the input so that any press or move shows the
  overlay.
- `onPlayPauseCommand` toggles playback. A pending seek preview is committed first.
- `onExitCommand` maps to `back`. The machine closes an open menu first, then hides the overlay, and the next press
  produces the `backToApp` effect that returns control to the host. A pending seek preview is cancelled before any of
  that.
- Left and right on the focused scrubber step the position by `ui.tv.seek_step_ms` (default 10 s, 1 s to 60 s).
  Left advances when the bar runs right to left. Holding the button repeats the step from the previewed position.
  The preview uses the machine's scrub state (`scrubBegin`, `scrubMove`), and the seek commits 700 ms
  after the last press, or when select or play/pause is pressed. Back cancels it.
- Up and down on the scrubber commit a pending preview and move focus.

The commit delay and the scheduler are injectable, so the tests drive them without sleeping. The package tests
exercise the remote controller and the headless machine. On Apple TV simulators, the `LuxRemote` Xcode scheme uses
[XCUIRemote](https://developer.apple.com/documentation/xcuiautomation/xcuiremote) to traverse the idle control
row in both directions. It checks that directional input skips unavailable controls and keeps focus on visible,
enabled controls at the edges of the row. A second test verifies that three presses of Back close Settings, hide
the controls, and return to the host. The Apple workflow publishes both cases in `Remote.xcresult` and
`remote-junit.xml`.

To repeat the UI test after packaging the tvOS simulator slice, run the following from the repository root.

```sh
xcodebuild test -project build/apple/swiftpm-consumer/RemoteTesting/LuxRemote.xcodeproj \
  -scheme LuxRemote -destination "platform=tvOS Simulator,id=<simulator-udid>" \
  -parallel-testing-enabled NO ARCHS=arm64
```

### Checklist for a physical remote

Use a reference Apple TV with a playable stream that has alternate audio and captions. Record the Apple TV model,
tvOS version, remote generation, and stream ID.

1. Start playback and let the controls hide. Wake them with the clickpad, then verify the focus returns to a visible,
   enabled control. Repeat with Play/Pause and confirm it also toggles playback.
2. Move focus through the controls in each direction. Choose another audio track and enable captions with the
   clickpad. Confirm the actual playback changes match the selected menu items.
3. On the seek bar, hold right, then repeat with left. Confirm the preview updates with each step and the seek commits
   after release. Start another preview and press Back to cancel it.
4. Open Settings and press Back three times. The first press closes Settings, the second hides the controls, and
   the third returns to the host.

## Packaging

`tools/apple/build_xcframework.py` copies `DesignTokens.swift` and `UiStringCatalogue.swift` from
`antumbra/generated` into the package at build time, so the generated sources stay single-sourced. The Apple slices
build with `LUX_BUILD_UI` on, which compiles the headless UI and the `lux_ui_*` entry points into the XCFramework.
The simulator workflow runs the `LuxConsumer-Package` scheme because the package now has two products.

## Simulator snapshots

`LuxUIRenderingTests` attaches PNG images for the visible controls, open settings menu, hidden overlay, buffering
indicator, and playback error panel to the simulator XCTest result bundle. It renders iPhone, iPad, and Apple TV
viewports in light and dark at the largest accessibility text size. The tests check that the media scrim keeps
the same appearance, the menu follows the colour scheme and stays within the viewport, and the hidden overlay
leaves the frame clear. Buffering and error snapshots use fixed view model inputs with the controls visible.
They render a hosted view to capture the native progress indicator. The indicator and error panel draw above
the control bar. The tests check that both overlays stay within the viewport edges and that the controls
leave the centre of the error panel readable. The controls wrap into two columns when the row is wider than
the viewport. The package harness compiles the generated icon catalogue for each simulator destination.
Paused, playing and scrubbing snapshots show the transport over a fixed media backdrop. They check that
the play and pause glyphs differ and that moving the scrub preview changes the seek bar.

Track and caption menus scroll when their choices exceed the player height. The back button stays in the menu
header, and changing submenus resets the scroll position. A caption menu with 24 tracks exercises the scroll
range at the largest accessibility text size. The test attaches the top and bottom of the menu in each appearance.

## Not yet built

- Fullscreen and rotation hand-over with `UIWindowScene.requestGeometryUpdate(_:errorHandler:)`, and the layering
  slots that #214 needs.
- Captions at the location D-15 chooses, with `MACaptionAppearance`.
- iPad multitasking behaviour.
- Playback-backed `XCUIRemote` tests for track selection and seek previews, and the physical Siri Remote checklist
  from #211.
- Reference snapshots for the remaining overlay states and the full player, and the XCUITest pass with
  `performAccessibilityAudit()` in the sample app.
- DocC coverage and an API baseline for the `LuxPlayerUI` module.
