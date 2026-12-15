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

`LuxPlayer` gives the binding two package-level hooks, the raw handle and a drain observer. The notify hook that the
player already uses to schedule `drainEvents()` also wakes the UI driver, so no second callback exists. A frame is
taken at most once for each wake-up. Taking a frame by hand while a model is attached steals its changes, so a host
that uses `LuxUIModel` does not call `takeFrame()` itself.

## Effects and presentation

The machine requests, and the platform performs, as [ADR-0040](../adr/0040-fullscreen-and-picture-in-picture.md)
says. `LuxUIModel.effectHandler` receives each host effect in order. A `requestPresentation` effect asks the app to
enter or leave fullscreen or Picture in Picture. The app performs the change, then calls
`LuxUIModel.notifyPresentation(_:)` with the mode that actually took effect, which can differ from the request.
`customAction`, `menuChoice`, `skipAd`, `setCaptionMirroring` and `adClickThrough` follow the same path.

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
to English.

## Accessibility

- Every control has a label from the catalogue, the button trait, and the selected trait while it is pressed.
- The seek bar and the volume bar are adjustable: VoiceOver increment and decrement send `seek(steps:)` and
  `volume(steps:)`. Their value is the machine's `value_text`.
- New announcements post an `AccessibilityNotification.Announcement`, assertive ones at high priority.
- The layout direction follows `modes.rtl`.
- tvOS has no drag gesture, so the seek bar there is operated through the focus engine and remote, which #211 adds.

## Packaging

`tools/apple/build_xcframework.py` copies `DesignTokens.swift` and `UiStringCatalogue.swift` from
`antumbra/generated` into the package at build time, so the generated sources stay single-sourced. The Apple slices
build with `LUX_BUILD_UI` on, which compiles the headless UI and the `lux_ui_*` entry points into the XCFramework.
The simulator workflow runs the `LuxConsumer-Package` scheme because the package now has two products.

## Not yet built

- The video host: a `UIViewRepresentable` that hosts the video layer needs the Apple playback port.
- Fullscreen and rotation hand-over with `UIWindowScene.requestGeometryUpdate(_:errorHandler:)`, and the layering
  slots that #214 needs.
- Captions at the location D-15 chooses, with `MACaptionAppearance`.
- tvOS focus and Siri Remote handling (#211) and iPad multitasking behaviour.
- Reference snapshots per device, and an XCUITest pass with `performAccessibilityAudit()`; both need an app target.
- DocC coverage and an API baseline for the `LuxPlayerUI` module.
