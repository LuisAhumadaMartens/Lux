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

The hold and the code belong to each renderer's input handling, not to a theme. The web renderer implements them
first. The desktop, native and television renderers follow with their statistics panels.

## Consequences

Viewers who do not know the gesture cannot find statistics, so documentation and support instructions have to state
it. Applications that relied on the button use `statsVisible`, or add their own control with `registerControl`. Physical
touch and remote input need checking on devices.
