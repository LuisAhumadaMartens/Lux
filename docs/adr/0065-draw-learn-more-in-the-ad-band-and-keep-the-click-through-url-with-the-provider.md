# 0065 — Draw Learn more in the ad band and keep the click-through URL with the provider

- **Status:** Accepted
- **Date:** 2026-12-15
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #177

## Context

[ADR-0042](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md) reduces the chrome to an ad band
during a break, and #177 asks the desktop renderer to offer Skip and Learn more by mouse and by keyboard. Skip
existed from end to end: a control, an intent, a host effect and `ProviderLifecycle::SkipAd`. Learn more existed
nowhere. The UI state machine of [ADR-0028](0028-headless-ui-state-machine.md) had no control, intent or effect for
it. `Ad` and `AdProviderEvent` carried no click-through, the provider contract of
[ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md) had no click operation,
and the VAST parser kept `ClickThrough` only next to the tracking URLs. Nothing in production joined the provider
contract to the UI machine either, because desktop ad playback (#169) waits for a maintainer decision.

Three facts shape the answer.

- **The URL is untrusted.** It comes from an ad server, often through several wrappers. A desktop host opens it
  with the system's URL opener, which starts whichever application has registered the scheme. A `file:` URL or an
  application scheme would start local software on the viewer's machine.
- **The click is measured.** VAST `ClickTracking` must fire when the viewer opens the advertiser's page, and only
  then. The built-in provider already fires it from its click event.
- **The ad rectangle is not Lux's to handle.** ADR-0042 says Lux never handles pointer events inside the ad
  rectangle, and the desktop renderer already keeps wheel and pointer input out of it.

The C ABI of [ADR-0051](0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md) projects
the machine to every renderer, so anything the machine carries is seen by every host.

## Decision drivers

- One gate for every input device: mouse, keyboard, remote and the API reach the same rule.
- An untrusted URL never reaches an opener unchecked.
- The advertiser's page opens exactly when the click is tracked.
- The change is additive in the installed C++ API and in the C ABI.
- The design does not depend on which start contract the maintainer chooses for #169.

## Considered options

1. **Make the ad rectangle clickable.** A click on the video opens the advertiser's page, as many web players do.
2. **A band control that carries the URL.** The ViewModel and the effect carry the click-through URL, and the host
   opens what the effect names.
3. **A band control that carries a flag.** The machine knows only that the current ad has a click-through. The
   provider keeps the URL and reports it with its click event.

## Decision

Chosen option: **3**.

### Control, intent and effect

- The machine gains the built-in control `ad_learn_more` (identifier 9) in the leading slot, with the label
  `control.ad_learn_more` and the icon `icon.open_external`. It is visible and enabled only during a break whose
  input owner is the UI and whose current ad has a click-through. It is hidden everywhere else, so the ViewModel
  rule that a hidden control is inert covers it. `ui.controls.hidden` removes it like any other control.
- The intent `OpenAdClickThrough` (`LUX_UI_INTENT_AD_CLICK_THROUGH`, 43) is allowed only while that control is
  enabled. It emits the host effect `AdClickThroughRequested` (`LUX_UI_EFFECT_AD_CLICK_THROUGH`, 6), which has no
  payload.
- `AdBreakStarted` gains `click_through`. The event is sent for each ad of a pod, so each ad sets its own skip
  state, pod position and click-through.
- Learn more has no keyboard shortcut. A keyboard reaches it with Tab and Enter, and a remote with focus
  navigation, which ad mode lets through whatever `ads.ui.keyboard_shortcuts_during_ads` says. Escape never
  activates it. Focus still moves to Skip when Skip becomes available.

### Provider contract

- `Ad` and `AdProviderEvent` gain `click_through_url`.
- `ProviderLifecycle` gains `ClickAd()`. It is not pure: a provider that does not override it refuses with
  `click_unsupported`, so existing providers keep compiling and a provider that draws its own UI keeps its own
  click handling.
- The built-in provider implements `ClickAd()` by emitting the click event that already drives `ClickTracking`. It
  refuses with `no_active_ad`, `no_click_through` or `destroyed`.

### What may be opened

A click-through is openable when it is an absolute `http` or `https` URL with a host, without user information,
backslashes, spaces or control characters, and at most 8192 bytes long. Everything else is dropped, and the ad
plays without Learn more.

The rule is applied three times, because each place can be reached without the others:

1. when a schedule is built from VAST, which takes the last `ClickThrough` declared for the creative (the InLine's,
   after any wrappers);
2. when the built-in provider starts an ad that a host built by hand;
3. in the bridge, before the opener is called, for providers Lux did not write.

### Bridge

`umbra::ads_ui::AdUiBridge` joins the provider contract to the UI machine, as `umbra::player_ui` joins the player
to it. It is passive. The host forwards every provider event and every host effect to it.

| Provider event | UI input |
| --- | --- |
| Break start | `AdBreakStarted` with the owner and the pod position |
| Ad start | `AdBreakStarted` with the skip state, the countdown to the skip offset and `click_through` |
| First progress | `AdPlaybackStarted` |
| Progress | `AdCountdownChanged` when the whole seconds left before Skip change |
| Skip becomes available | `AdSkipAvailable` |
| Pause, resume | `AdPlaybackPaused`, `AdPlaybackResumed` |
| Break end, all ads completed | `AdBreakEnded` |

| Host effect | Provider call |
| --- | --- |
| `SkipAdRequested` | `SkipAd()` |
| `AdClickThroughRequested` | `ClickAd()` |
| `AdPauseRequested` | `PauseAd()` |
| `AdResumeRequested` | `ResumeAd()` |

[ADR-0073](0073-route-ad-band-playback-to-the-provider.md) covers the two playback requests.

The bridge opens the page when the provider reports the click, not when the effect arrives. A click that the
provider refuses opens nothing and tracks nothing, and a click the host reports for its own reasons opens the same
page. After opening, the bridge pauses the ad when `ads.click_through.pause_on_click` is set.

The bridge offers Learn more only when the provider leaves the UI to Lux, the host gave it an opener and the URL is
openable. A host with nowhere to open a page, such as a television, gives no opener and never shows the control.

## Consequences

**Positive**
- Mouse, keyboard, remote and API activation pass one gate. The desktop renderer draws `ad_learn_more` through
  the labelled-control path it already had for the live badge.
- No URL crosses the C ABI, so a renderer cannot be tricked into opening one and a host has one place to audit.
- The click is tracked and the page is opened by the same event.
- Hosts written against the previous provider contract and the previous ABI keep working.

**Negative / costs**
- A click on the ad picture itself does nothing on desktop, which differs from many web players.
- The ad band holds one more control, which matters on narrow players.
- A click-through that uses another scheme, such as an application store link, is not offered.
- A new shared icon, `open_external`, joins the icon set.

**Follow-ups**
- #169 gives the bridge its production caller: it forwards provider events and host effects, supplies the opener
  and calls `LeaveAdMode()` when the AdManager abandons a break.
- #173 and #175 keep the web on the provider's own UI, where Lux shows no Learn more.
- The Android and Apple renderers (M6 and M7) draw `ad_learn_more` from the same ViewModel and register it with the
  band as a friendly obstruction.

## Pros and cons of the options

### 1 — Clickable ad rectangle
- Good, because it matches what viewers know from web players and needs no room in the band.
- Bad, because it breaks ADR-0042's rule that Lux handles no pointer input inside the ad rectangle, it has no
  keyboard or remote equivalent, and a click meant to wake the chrome would leave the player.

### 2 — Band control that carries the URL
- Good, because the host needs no second source for the URL.
- Bad, because an untrusted URL then reaches every renderer and every host through the ViewModel and the effect,
  each of which would have to validate it, and because the page could open without the provider tracking the click.

### 3 — Band control that carries a flag
- Good, because the URL has one owner and one check before the opener, tracking and opening cannot drift apart, and
  the ABI grows by two enumerators.
- Bad, because the host must forward provider events to the bridge to learn the URL.

## References

- [IAB VAST 4.3](https://github.com/InteractiveAdvertisingBureau/VAST4.x/blob/main/4.3.md), `VideoClicks`
- [ADR-0008](0008-ads-architecture.md), [ADR-0042](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md),
  [ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md)
- [UI state machine](../architecture/ui.md), [UI projection](../architecture/ui-projection.md)
