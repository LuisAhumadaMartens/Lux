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

## Amendment (2026-12-30): opt-in error details

The setting `ui.error.details`, off unless the application turns it on, adds More details to the error card. The
application chooses, not the theme, because the rows tell a viewer about the delivery of the video.

The shared UI builds the rows, so every renderer shows the same ones. It reads an allowlist from the recorded
error context and its causes: the HTTP status, the host of the address, the number of attempts with its limit, and
the codec strings. The host keeps only letters, digits and `.-_:[]`; the scheme, user information, default port,
path, query and fragment are dropped. Free text in the context, such as a reason or a cause, is never shown. The
name and the reason of the error come from the catalogue. An error with none of the recorded values offers no
details. The server row is the host, as the approved design draws it, rather than the whole origin.

The intent `ToggleErrorDetails` opens and closes the rows, Back closes them before anything else, and a copy made
while they are open includes them. A player under 480 pixels wide gives the whole card to the rows, with a Back
button, and one under 240 pixels offers no details. The menu style decides how they open, with the numbers in
`tools/design/error_defaults.py`.

## Amendment (2026-12-31): a lost connection

The engine now reports a dropped connection. A retry counts when the transfer got no HTTP answer, or broke off after
a successful one. A server that answers with an error is not a lost connection. HLS and DASH media requests and HLS
playlist refreshes report it. A progressive file has no retry in the middle of playback, so it reports none.

The signal travels on the player's internal event queue to the shared UI, so the public API and the C ABI gain
nothing. Data from the same stream or playlist ends the loss.

- The UI speaks up at the second retry, or at the only one when the application allows a single retry. One dropped
  request that the first retry recovers stays silent.
- While the loaded part plays or is paused, `modes.notice` carries `kind` `connection_lost`, with `code` 0.
- While the spinner shows, `modes.reconnecting` carries `attempt` and `attempts`. It is withheld during an ad break.
- When the connection is back after either of those, `modes.notice` carries `connection_restored`.

The reconnecting state takes its numbers from the token generator, like the notice, and is the same for every menu
style, so it adds no theme member of its own. The theme format gains `detailed`, false unless a theme sets it: a
detailed theme shows the code of a warning's notice and the number of the running attempt. It is a manifest member
of contract 2.
