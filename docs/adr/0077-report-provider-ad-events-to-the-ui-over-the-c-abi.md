# 0077 — Report provider ad events to the UI over the C ABI

- **Status:** Accepted
- **Date:** 2026-12-23
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #25

## Context

The UI machine enters ad mode only on its ad inputs. `umbra::ads_ui::AdUiBridge` produces them from a C++ ad
provider. The web IMA provider of [ADR-0075](0075-create-the-web-ima-provider-from-one-attach-call-after-the-output-commits.md)
is written in JavaScript and reaches the machine only through the C ABI, which had no ad input. During a real break
`<lux-player>` therefore stayed in content mode: its controls lay under the ad, and Play and `k` started the content
(#1912).

[ADR-0051](0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md) expected the
`AdManager` to feed the driver inside Umbra without an ABI change. That holds for a provider written in C++. It does
not hold for a provider that lives in the host's language.

## Decision drivers

- One behaviour in every renderer: the skip countdown, the pod position and the ad phases are decided once.
- The provider stays where its SDK is, in the host's language.
- An ABI addition that the Android and Apple IMA providers can use as well.

## Considered options

1. **A provider event on the UI handle** — the host reports what its provider observed, in the vocabulary of
   `AdProviderEvent`, and Umbra translates it.
2. **One C function or intent per machine input** — the host translates provider events into ad mode itself.
3. **Derive ad mode from the client-side break reports** — `umbra::player_ui` watches the player.
4. **A provider proxy behind the `AdManager`** — the whole provider contract crosses the ABI.

## Decision

Chosen option: **1**.

- `lux_ui_report_ad_event(ui, &event)` takes a `lux_ui_ad_event`: a `LUX_UI_AD_EVENT_*` type, `LUX_UI_AD_FLAG_*`
  flags, the zero-based pod position and the pod size, the position in the creative and the skip offset in seconds. A
  negative or non-finite time means that it is not known. The flags carry the two provider capabilities that the
  machine needs, so the UI handle holds no provider registration.
- The translation moves from `AdUiBridge` into `umbra::ads_ui::AdUiTranslator`, which the bridge and the C ABI share.
  The translator builds wherever the UI builds, without the `AdManager`.
- The requests come back through the existing `LUX_UI_EFFECT_SKIP_AD`, `LUX_UI_EFFECT_AD_PAUSE` and
  `LUX_UI_EFFECT_AD_RESUME` effects, which the host applies to its provider.
- A host reports the events of linear breaks only. A creative that plays beside the content must not enter ad mode.
- Click-through stays with a provider that draws its own control, as IMA does. A host that draws Learn more itself
  needs a later addition.
- On the web, `LuxUi.reportAdEvent` and `<lux-player>.reportAdEvent` wrap the call, and the `attachImaAds` session
  uses them. The session also carries the player's volume and mute to the creative.

The function is an addition, so `LUX_C_API_VERSION` stays 1.

## Consequences

**Positive**
- The web player enters ad mode in real IMA breaks, with the same rules as the desktop player.
- A provider in Kotlin or Swift can feed the same UI without a second translation.

**Negative / costs**
- The ABI grows by one function, one struct and two enumerations.
- A host has to report the events in order. A missed `LUX_UI_AD_EVENT_BREAK_END` leaves the UI in ad mode until the
  next one.

**Follow-ups**
- Native bindings call the function when their IMA providers land.

## Pros and cons of the options

### A provider event on the UI handle
- Good, because the translation and its tests exist once.
- Good, because the event vocabulary is already the provider contract.
- Bad, because the host repeats two capability flags on each event.

### One function or intent per machine input
- Bad, because every host would copy the countdown and first-progress rules.

### Derive ad mode from the break reports
- Good, because nothing is added to the ABI.
- Bad, because the reports say nothing about pause, resume, the skip offset or the pod.

### A provider proxy behind the `AdManager`
- Good, because scheduling and tracking could be shared too.
- Bad, because IMA schedules its own breaks and fires its own beacons, and the proxy needs callbacks across the ABI.

## References

- [ADR-0042](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md), [ADR-0051](0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md), [ADR-0075](0075-create-the-web-ima-provider-from-one-attach-call-after-the-output-commits.md)
- #1912
