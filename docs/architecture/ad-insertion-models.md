# Ad insertion models

Lux plays ads under three insertion models. They differ in who puts the ad into the playback, in what the player
receives and in what `currentTime` reports. This glossary defines the three models, providers, formats and
presentation strategies. It also fixes how the names are written in code, settings, errors, labels and documents.

[ADR-0048](../adr/0048-map-ad-timelines-explicitly-and-split-current-time-by-ad-model.md) defines the time rule of
each model. [ADR-0086](../adr/0086-commit-one-ad-model-per-load-from-explicit-offers.md) defines the planned
one-model-per-load rule, its fallbacks and how the choice will be reported.

## The three models

| Model | Acronym | In identifiers | Who inserts the ad | What the player receives | `currentTime` |
|---|---|---|---|---|---|
| Client-side ad insertion | CSAI | `client_side`, `ClientSide` | The client. It requests the ads itself, pauses the content and plays them | The content stream, plus ad responses and ad media that it fetches separately | Content time |
| Server-side ad insertion | SSAI | `stitched`, `Stitched` | The server. It stitches the ads into the stream before the client sees it | One stream that already contains the ads | Presentation time of the stitched stream |
| Server-guided ad insertion | SGAI | `server_guided`, `ServerGuided` | The client, on the server's instruction. The manifest signals each break and the client fetches and plays the ad assets | The content stream with break markers, plus the ad assets that the markers name | Content time |

A stream with no ads has the model `none`. `umbra::ads::AdModel` lists the four values: `kNone`, `kClientSide`,
`kServerGuided` and `kStitched`.

- **CSAI** covers VAST and VMAP, whether the built-in provider or an IMA SDK requests and plays them.
- **SSAI** covers every stream whose ads arrive as part of the stream: extra segments, extra periods or
  discontinuities. The word for it in identifiers is *stitched*. *Server-side* alone is avoided, because the server
  takes part in SGAI too.
- **SGAI** covers HLS Interstitials and DASH Alternative MPD events. The content under a server-guided break is not a
  stitched stream: it is what plays when the break is not scheduled.

## Words that are not models

### Providers

A provider is the code or the service that supplies ads. One provider can serve more than one model, so a provider
name never stands for a model.

| Name | What it is | Models it serves |
|---|---|---|
| Built-in provider | Lux's own VAST 4 and VMAP provider in `umbra::ads` | CSAI |
| IMA | Google's Interactive Media Ads SDKs for HTML5, Android, iOS and tvOS, in their client-side form | CSAI |
| IMA DAI | Google's Dynamic Ad Insertion product and its SDKs. Full service streams are stitched by Google | SSAI, and SGAI in its server-guided mode |
| Pod Serving | A delivery of IMA DAI in which Google supplies the ad pods and the publisher's own stitcher, or the client, inserts them | SSAI when a stitcher inserts the pods, SGAI when the client does |

"DAI" is Google's product name. It is written only as part of "IMA DAI", or when a Google product name is quoted, and
it never names a model. A stitched stream from any other vendor is SSAI and is not "DAI".

### Formats and signals

| Name | What it is | Model |
|---|---|---|
| VAST, VMAP | The IAB formats for one ad response and for a schedule of breaks | CSAI |
| HLS Interstitials | `EXT-X-DATERANGE` tags with the class `com.apple.hls.interstitial`, which schedule separate assets on an HLS timeline | SGAI |
| DASH Alternative MPD events | The `InsertPresentation` and `ReplacePresentation` events of ISO/IEC 23009-1, which schedule another MPD on a DASH timeline | SGAI |
| SCTE-35 | A marker of a splice point. It says where a break may go and inserts nothing | Used by SSAI and SGAI systems |
| ID3 and `emsg` timed metadata | Data carried in the stream, which a provider such as IMA DAI reads to follow a stitched break | Used by SSAI providers |

"Interstitial" names the HLS format and the code that is specific to it, such as `InterstitialSchedule`, the
`ads.interstitials.*` settings and the `interstitials` feature of a URL player. Code that serves the model in every
format is named for the model.

The offline manifest fixture `apple_interstitial_media.m3u8` uses the programme date-time anchor, date ranges and
first eleven segment durations from the 240p video rendition of the
[Apple TV Trailer Interstitial stream](https://developer.apple.com/streaming/examples/tv-trailer-interstitial.html),
as retrieved on 29 December 2026. Local placeholders stand in for the primary segment and initialisation URIs.
The parser reads the fixture without fetching media or the asset list. The expected break starts are 10, 25
and 55 seconds from the programme anchor. All three date ranges explicitly carry a zero resume offset, including
the final range with a 600-second declared duration and a 10-second playout limit.

### Presentation strategies

How a break is played is not a model either. A server-guided break plays *in place* on the content's pipeline, on a
*second pipeline*, or *natively* through a URL player such as `AVPlayer`
([interstitial splicing](interstitial-splice.md), [URL player](url-player.md)). A client-side break plays in the
provider's own element or on the content's output
([ADR-0043](../adr/0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md),
[linear ad playback](linear-ad-playback.md)). The strategy
changes with the platform, and the model does not.

## Naming rules

1. **One name per model.** In prose, write CSAI, SSAI and SGAI, or client-side, stitched and server-guided. In
   identifiers, setting values, fixture values and enumerators, write `client_side`, `stitched` and `server_guided`
   in the casing of the language. The acronyms may appear in test and file names for the same three models.
2. **Providers stay providers.** IMA, IMA DAI and Pod Serving name products. Write "a stitched stream from IMA DAI"
   or "an SSAI provider such as IMA DAI", not "a DAI stream" or "DAI/SSAI".
3. **Formats stay formats.** A type, function or setting that works for HLS Interstitials and for DASH Alternative
   MPD events alike carries the model name. The public break type is `ServerGuidedAdBreak` in C++,
   `lux_server_guided_ad_break` in the C ABI and `LuxServerGuidedAdBreak` in the JavaScript, Swift and Kotlin SDKs.
4. **A variant is not a model.** The conformance fixture value `stitched-live` is the stitched model on a live
   source, where content time equals presentation time. It is not a fourth model.
5. **No generic "dynamic ad insertion".** The phrase means Google's product to some readers and any server-side
   insertion to others. Name the model.

## Where the names appear

| Place | Client-side | Stitched | Server-guided |
|---|---|---|---|
| `umbra::ads::AdModel` | `kClientSide` | `kStitched` | `kServerGuided` |
| `umbra::player::Player` | `SetClientSideAdBreaks`, `ClientSideAdBreak` | `SetStitchedAdBreaks`, `StitchedAdBreak` | `SetServerGuidedAdBreaks`, `ServerGuidedAdBreak` |
| C ABI | `lux_player_set_client_side_ad_breaks`, `lux_client_side_ad_break` | `lux_player_set_stitched_ad_breaks`, `lux_stitched_ad_break` | `lux_player_set_server_guided_ad_breaks`, `lux_server_guided_ad_break` |
| JavaScript, Swift and Kotlin | `setClientSideAdBreaks`, `LuxClientSideAdBreak` | `setStitchedAdBreaks`, `LuxStitchedAdBreak` | `setServerGuidedAdBreaks`, `LuxServerGuidedAdBreak` |
| Conformance fixtures | `client-side` | `stitched`, `stitched-live` | `server-guided` |

Settings are named for what they configure. `ads.ima.*` configures a provider, `ads.interstitials.*` and
`ads.dash.alternative_mpd.enabled` each configure one format of SGAI, and `ads.seek.play_skipped_breaks` applies to
every model. No error code or issue label names a provider as a model: the `area:ads` label reads "CSAI, SSAI,
SGAI".

## What works today

ADR-0086 holds the matrix of which output can present which model. The table below is the state of the code.

| Model | State |
|---|---|
| CSAI | The built-in provider plays inline VAST and VMAP in the desktop window. IMA HTML5 plays on the web when the output is Media Source Extensions, including `ManagedMediaSource`. The IMA providers for Android, iOS and tvOS are planned |
| SSAI | Every output plays a stitched stream as ordinary content. A provider mapping supplies the conversion between stream and content time. Use `SetStitchedAdBreaks()` to supply the break table and the skip and jump restrictions. The web helper for IMA DAI requests the stream; it is not joined to the ad manager yet |
| SGAI | Lux parses HLS Interstitials and DASH Alternative MPD `ReplacePresentation` events. The splicer plays their assets in tests. Wiring the pipeline schedule into playback belongs to [#256](https://github.com/LuisAhumadaMartens/Lux/issues/256). The URL-player contract carries a per-load request, a schedule and a separate break clock. The fake port exercises all three. AVPlayer plays primary content through markers until explicit offers ([#2300](https://github.com/LuisAhumadaMartens/Lux/issues/2300)) and ordered native presentation ([#2302](https://github.com/LuisAhumadaMartens/Lux/issues/2302)) are available. |

The rule that commits one model per load exists as `umbra::ads::SelectAdModel` in the `umbra::ad_timeline` library,
with the setting `ads.unsupported_model` and the error `AdModelUnavailable` (7002). The function takes the ordered
candidates, the settings that switch a model off and one support answer per candidate. When the list contains
offers, the function considers only those offers and reports the chosen offer's zero-based position among them.
Without offers it considers only the first signal. The decision includes the model, the reason and every
abandoned candidate with its cause. The first valid non-empty break list or mapping decides the model.
On the pipeline, setters called while the load is waiting for its output return true for valid input. Their data takes
effect only if it belongs to the first signalled model and that model is supported. An unsupported first signal commits
the load to no ads under `ads.unsupported_model = play_content` and fails it with `AdModelUnavailable` under `fail`.
Once the load is committed, setters for another model return false until the next load, and so do non-empty setters
after a load that failed while waiting. Empty lists and null mappings still clear their own data. A seek made while the
load is waiting is resolved through the selected clock and restrictions once the first signal is decided, as the
[ad timeline](ad-timeline.md) describes. Offers and the
report of the decision follow in [#2300](https://github.com/LuisAhumadaMartens/Lux/issues/2300).

The [ads guide](../guides/ads.md) describes what an integrator can use, and the [ad timeline](ad-timeline.md)
describes the time mapping.
