# 0103 — Time playback notices in the shared UI

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2322

## Context

`modes.warning` carries the latest warning of a load for as long as it stands. It does not say whether to show
anything. The approved design shows only some warnings, as a short notice that does not stop playback, take focus or
cover an ad.

## Decision

The UI machine decides which notice to show and publishes it as `modes.notice`, `null` or `{code, sequence}`.
`modes.warning` keeps its meaning.

- A notice follows a new warning with code 8004, 4004, 6001, or 3001 with severity `degraded`. Other warnings are
  only logged and leave a standing notice alone.
- It leaves after six seconds of a machine timer, or at the `DISMISS_NOTICE` intent. A new load, a cleared source or
  a fatal error removes it at once.
- It is withheld, while its time still runs, during an ad break, with a menu open, while the spinner shows, at the
  end, and in picture in picture. The 3001 text names where the video ends, so it also needs a known duration on a
  source that is not live.

Renderers draw what the section names and write the text from the code. They do not keep their own timers or lists.

## Consequences

Web and desktop behave alike, and the native ports get the same rules when they draw the notice. Adding a notice kind
changes the machine, the string catalogue and each renderer. `LUX_UI_INTENT_DISMISS_NOTICE` is a new C ABI constant.

## Amendment (2026-12-30): the menu style chooses the card

A theme's `settingsMenu` also chooses how the error screen and the notice look: `panel`, `sheet`, `drawer` or
`list`. The approved design ties the three together, so the theme format gains no member and no contract
version. A later design that separates them adds its own member then.

The theme still cannot restyle the reconnecting state, and the diagnostic details are not drawn, because the UI
receives neither a retry signal nor the recorded details.
