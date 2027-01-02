# 0098 — Render plug-in panels with the settings menu

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2876

## Context

Web and desktop already render a tree of settings pages, choices and toggles. The player rebuilds that tree when
tracks change. Its choice identifiers can change playback speed, select a track or switch quality. An app needs
to present its own options, keep them open through track changes and receive the viewer's selection.

## Decision drivers

A panel must inherit the current theme, input behaviour and language direction. The player owns focus and the ad
provider owns the ad rectangle. The app owns the meaning of its items.

## Considered options

1. Give the app a drawing surface and input events. Each app would have to implement remote navigation,
   accessibility and theme changes.
2. Insert app pages into the settings catalogue. Track updates and player commands would then share a namespace
   and lifecycle with unrelated app content.
3. Give the UI machine a separately owned page that uses the same parts and navigation as settings.

## Decision

Use the third option. Each player shows one page tree at a time. The app supplies an immutable description with
a panel identifier, stable item identifiers and localised labels. A page holds ordered children. Back returns
to its parent or closes the root. A choice closes the panel and a toggle keeps it open. Activation reports the
panel and item identifiers to the app. The app owns selected values and supplies the updated description.

The shared vocabulary also reserves title and body text, action buttons, disabled items, correct and wrong
answers and a numeric percentage result. Text and results are read-only. Disabled items cannot be activated.
A theme styles these roles once. Its settings style and motion apply to all panels, including reduced motion.
The theme contract exposes foreground tokens for correct, wrong and disabled choices and for percentage results.
Their defaults alias the played accent, primary text, disabled text and played accent respectively. Action buttons
use the player's button-state tokens. Apps supply data only. Lux owns drawing, hit testing, focus and the
accessibility tree.

The plug-in layer sits above controls and below both ad layers. The default desktop renderer paints the menu
after the controls. The default web layer uses the next stacking level above controls. Both use the settings
surface, row metrics, selection indicator and Back affordance. The renderer omits the panel throughout an ad.
Starting an ad discards an open page, and requests during the break are ignored. The app must open it again
afterwards. Entering picture-in-picture also dismisses the page.

## Consequences

Track updates only change the settings catalogue. Opening a plug-in page has no effect on the availability or
expanded state of the settings button. The host receives choices even when their identifiers match player
commands. Settings and plug-ins share the work of adapting the parts to new themes and input devices.

The desktop and web entry points accept the reserved content, action, disabled, answer and result roles under the
same panel ownership and dispatch rules. The named choice and result tokens let themes customise these roles while
the panel inherits the active settings-menu surface and motion.

## References

- [Headless UI state machine](0028-headless-ui-state-machine.md)
- [Ad input and stacking](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md)
