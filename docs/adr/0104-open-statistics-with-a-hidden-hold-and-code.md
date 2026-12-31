# 0104 — Open statistics with a hidden hold and code

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Decider:** @LuisAhumadaMartens
- **Issue:** [#1686](https://github.com/LuisAhumadaMartens/Lux/issues/1686)

## Context

Playback statistics are for developers and support staff. A button in the control bar gives every viewer a control
that most of them never need, and takes room from the controls they use. The way in still has to work with a mouse, a
finger, a keyboard and a television remote.

## Decision

Take the statistics button out of the control bar. Holding the settings button for five seconds shows five squares,
and entering up, right, down, left and up opens the statistics panel. A press that ends early opens the settings.
Keyboards can also enter the code with Alt and the arrows. Every theme uses the same way in.

Some touch screens report a finger as a mouse. There, a scroll over the squares counts as a swipe, and a long press
that arrives as a right click shows the squares at once, because such a press cannot be timed.

`ui.statistics.enabled` is a viewer setting, on by default. When it is off there is no hold, no code and no panel.
It is independent of `qoe.enabled`. A player narrower than 240 CSS pixels and an ad break never offer statistics.
Applications open the panel through their renderer's API.

The hold and the code belong to each renderer's input handling, not to a theme. The web and desktop renderers
implement them. The native and television renderers follow with their statistics panels.

## Consequences

Viewers who do not know the gesture cannot find statistics, so documentation and support instructions have to state
it. Applications that relied on the button use `statsVisible`, or add their own control with `registerControl`. Physical
touch and remote input need checking on devices.

## Amendment, 2026-12-30: one report behind every panel

Every theme shows the same rows and graphs, so their numbers come from the engine and not from a renderer. While a
player collects its playback history it also keeps session totals that `qoe.enabled` does not reach, and the facts of the
chosen streams. The C ABI gains `lux_player_set_playback_report_enabled` and `lux_player_get_playback_report`, which
returns that report as JSON. JSON keeps the set of rows free to grow without a new struct in the ABI. The report stays on
the device.


## Amendment, 2026-12-30: the desktop panel

The desktop renderer draws the same panel from the same report, which it reads once a second while the panel is open.
Escape closes the panel and the copy shortcut, Ctrl+C or Command+C, copies every row as text. A screen reader reads the
rows from one group and closes the panel with its button. While the squares are shown, keys enter the code and do not
reach playback. In a player narrower than 480 pixels the squares are smaller, as are the gaps and the word "Swipe", and
smaller again under 340; the web renderer uses the same sizes. A player narrower than 480 pixels shows only the numbers,
unless it is upright: there the graphs stay below the numbers, on the web and on desktop.

## Amendment, 2026-12-30: a settings row in detailed themes

A theme may also list Statistics in its settings menu, as the official themes with detailed quality information do. The
row is added by the shared settings menu, last, and only while `ui.statistics.enabled` is on and the player is at least
240 pixels wide. Choosing it closes the menu and opens the panel without the squares. The hold and the code stay as they
are. A host that draws the themed menu but no statistics panel does not get the row.

The look of the panel is the theme's `statistics.surface`
([ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md#statistics)). On desktop a screen
reader can also press the copy button.
