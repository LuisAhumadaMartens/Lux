# 0096 — Offer Learn more for a host-reported ad with a click-through

- **Status:** Accepted on merge
- **Date:** 2026-12-29
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #25

## Context

[ADR-0077](0077-report-provider-ad-events-to-the-ui-over-the-c-abi.md) gave hosts `lux_ui_report_ad_event` and left
click-through with providers that draw their own control. It noted that a host drawing Learn more itself needed a later
addition. Without it the built-in `ad_learn_more` control of
[ADR-0065](0065-draw-learn-more-in-the-ad-band-and-keep-the-click-through-url-with-the-provider.md) could never appear
through the C ABI, so no Kotlin, Swift or web UI could offer or test it, and #193 could not reach it with a remote.

## Decision drivers

- The click-through URL stays with the provider, as ADR-0065 decides.
- An addition that older hosts can ignore.

## Considered options

1. **A provider flag** — the host says that the creative has a click-through and keeps the URL.
2. **A URL on the provider event** — the URL crosses the ABI and Umbra validates it.

## Decision

Chosen option: **1**.

- `LUX_UI_AD_FLAG_CLICK_THROUGH` on `LUX_UI_AD_EVENT_AD_START` offers Learn more for that ad. Each ad of a pod sets it
  again.
- Activating the control emits `LUX_UI_EFFECT_AD_CLICK_THROUGH`, and the host opens its own URL, pausing the creative
  if it wants to. The host is responsible for opening only URLs that are safe to open.
- The flag is ignored beside `LUX_UI_AD_FLAG_PROVIDER_RENDERS_UI`.

The flag is an addition, so `LUX_C_API_VERSION` stays 1.

## Consequences

**Positive**
- A host that draws its own ad controls through the Lux UI offers the same Skip and Learn more on every renderer.

**Negative / costs**
- Umbra does not check the URL, because it never sees it. The built-in provider's checks do not cover a host's own.

**Follow-ups**
- None. IMA providers draw their own click-through and do not set the flag.

## Pros and cons of the options

### A provider flag
- Good, because no URL or string lifetime crosses the ABI.

### A URL on the provider event
- Bad, because the effect would still have to tell the host to open a URL that the host already holds.
