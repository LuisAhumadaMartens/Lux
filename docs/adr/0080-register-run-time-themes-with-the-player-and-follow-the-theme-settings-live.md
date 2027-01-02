# 0080 — Register run-time themes with the player and follow the theme settings live

- **Status:** Accepted
- **Date:** 2026-12-25
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1764

## Context

[ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) says that an app registers a
bundle with a player's UI module, that it may pass the digest it expects, and that selecting a theme is a `live` change
of `ui.theme.id` that is swapped between two frame-coalesced snapshots. It leaves the public surface open.

Three things were missing.

- The registry rules of "Identity, versions and compatibility" exist as `umbra::theme::ThemeRegistry`, but nothing
  public reaches them.
- The C ABI opened the theme once, in `lux_ui_create`. A later change of `ui.theme.id` or `ui.theme.options` did
  nothing on the web, Apple and Android. The desktop window opened the theme again by itself, so the two paths had
  begun to differ.
- Nothing applied `ui.theme.signature` when a theme was selected.

The amendment "Compiled themes by default" adds a constraint: a default build holds no theme parser, and registration
exists only with `LUX_THEME_RUNTIME_LOADER`. A binding must still link against one ABI.

## Decision drivers

- One set of rules for registration and selection in every renderer.
- The same symbols in a build with and without the runtime loader.
- A UI can be created with a registered theme already selected.
- A renderer needs no new state: a switch reaches it through the sections it already reads.
- Every diagnostic reaches the app, for a registration and for a selection.
- Signatures (#1771) join later without another function.
- State belongs to a player, never to the process.

## Considered options

1. **Register with the player, select through the settings, read a report** — the player holds the themes, the UI
   follows three settings, and one JSON report describes the latest attempt.
2. **Register with the UI handle** — the UI holds the themes.
3. **A selection call beside the setting** — `lux_ui_select_theme(ui, id)` returns the outcome, and the setting only
   seeds the first theme.
4. **Diagnostics in the registration call** — the caller passes a buffer or a callback for the report.

## Decision

Chosen option: **1**.

### Registration

`lux_theme_register(player, &registration, &registered)` takes a `lux_theme_registration`: the bytes of a `.lux` bundle,
an optional SHA-256 digest as hexadecimal text, and `LUX_THEME_REGISTRATION_*` flags for an explicit downgrade and an
explicit change of publisher. The signature of #1771 joins the end of the structure and is negotiated through
`struct_size`.

- The themes belong to the player. A player creates its theme store on first use and releases it when it is destroyed,
  so a bundle can be registered before `lux_ui_create` and the UI can start with it.
- `LUX_STATUS_OK` means that the call ran. `registered` says whether the player now holds the bundle. A refused bundle
  is an answer, not a misuse of the ABI, so it does not borrow `LUX_STATUS_INVALID_ARGUMENT`.
- A build without the runtime loader returns `LUX_STATUS_UNSUPPORTED` after it writes a report with the rule
  `theme.registry.unavailable`, so a binding can return the reason and not only a status. A build without the UI module
  returns `LUX_STATUS_UNSUPPORTED` and has no report.
- The signature policy is the player's `ui.theme.signature` at the time of the call.
- A registration changes a UI only when its settings select the registered `id`. The UI then selects the bundle at once,
  which also covers a selection that failed earlier because the `id` was not registered yet. A theme author therefore
  sees each saved bundle without touching a setting. That selection can still fail, for example on a malformed option
  entry, so `applied` and `diagnostics` say whether the bundle is drawn.

### The report

`lux_theme_read_report(player, json, &json_size)` reads the report of the player's latest registration or selection as
canonical JSON, with the buffer rule of `lux_ui_read_section`.

| Member | Meaning |
| --- | --- |
| `operation` | `registration` or `selection` |
| `registered` | Registration only: whether the player holds the bundle |
| `version` | Registration only: the version of the bundle, when it was read |
| `applied` | Whether this operation attached the theme named by `id` to the UI |
| `id` | The identifier of the bundle or of the selected theme |
| `diagnostics` | Every diagnostic, each with `severity`, `rule`, `file`, `member` and `message` |

Settings are written on the owner thread and their listeners run before the call returns, so an app that sets
`ui.theme.id` can read the outcome in its next statement. `lux_ui_create` writes the report too, which gives the reason
when it refuses a UI for its theme.

### Selection

A UI follows `ui.theme.id`, `ui.theme.options` and `ui.theme.signature`. When one of them changes, the UI opens the
selected theme with the renderer's gamut and contexts and attaches it. The theme sections and the layout change
together and reach the renderer in its next frame. The pipeline is not involved.

- A selection that fails leaves the previous snapshot and settings in place and writes its diagnostics to the report.
- This works in every build. A default build switches between its compiled themes, which is what the website's theme
  switcher needs.
- With `ui.theme.signature` set to `required`, registration is refused until signatures are verified, and a selection
  sees only the themes of the build. When the policy becomes `required` while the UI draws a registered theme, the UI
  returns to the build's theme of that `id`, or to the build's default theme, without the options of the settings when
  they do not apply to it.

### One store for every renderer

`umbra::theme::ThemeStore` holds these rules. `MakeEmbeddedThemeStore` serves the compiled themes of a default build and
registers nothing. `MakeRuntimeThemeStore` adds the registry and exists only in `umbra::theme`, so a default build
still links no parser. The C ABI picks one at link time.

The other surfaces wrap the same store and add no rule of their own:

- **Desktop.** `DesktopWindow::RegisterTheme` takes the same request and returns the report as a C++ value. The window
  replaces its own reading of `ui.theme.id` with the store.
- **Web.** `LuxPlayer.registerTheme(bytes, options)` returns the parsed report and `LuxPlayer.getThemeReport()` reads
  the latest one. The web coverage gate wants every C ABI function bound, so both arrive with the functions.
  `<lux-player>` is to follow `ui.theme.id` without rebuilding its UI. The npm package ships compiled themes, so its
  `registerTheme` returns the report that the build cannot register.
- **Apple and Android.** The Swift and Kotlin SDKs wrap the two C functions.

The functions are additions, so `LUX_C_API_VERSION` stays 1.

### Amendment, 2026-12-31: an unknown identifier at creation

`lux_ui_create` no longer refuses a UI when `ui.theme.id` names a theme that the player does not hold. It draws the
default theme, reports the selection with `applied` false and the requested `id`, and applies the requested theme when
a registration supplies it. A live selection of an unknown identifier still keeps the drawn theme.

## Consequences

**Positive**
- Every renderer switches themes the same way, and a renderer written against the theme sections needs no change.
- An integrator learns why a bundle or a selection was refused from the product, not from a log.
- A build without the loader pays for a store of compiled themes and the report, and for no parser.

**Negative / costs**
- The ABI grows by two functions, one structure and two flags.
- The report is one slot for each player. An app that wants the report of a registration reads it before its next
  theme operation.
- Registration copies the bundle once, because the registry keeps what it parsed.

**Follow-ups**
- `DesktopWindow::RegisterTheme` and the store in the desktop window.
- A web element that follows the theme sections of a live switch.
- The playback evidence of #1764 on the web and on desktop, and the 1 ms switch budget in Chromium.
- Signature verification (#1771) extends `lux_theme_registration` and lets `required` admit verified bundles.

## Pros and cons of the options

### Register with the player, select through the settings, read a report
- Good, because the setting stays the single source of the selection, as ADR-0069 decided.
- Good, because the order of registration and UI creation does not matter.
- Bad, because the outcome of a selection is read in a second call.

### Register with the UI handle
- Good, because the themes and their only reader share a lifetime.
- Bad, because a player whose settings name a registered theme cannot create its UI: the UI must exist before the
  bundle can be registered.

### A selection call beside the setting
- Good, because the outcome is the return value.
- Bad, because the setting and the call can disagree, and the settings panel, permalinks and stored user values would
  each need a second path.

### Diagnostics in the registration call
- Good, because one call does everything.
- Bad, because a buffer that is too small would need the registration to run twice, and a callback crosses the ABI
  for something a pull serves.

## References

- [ADR-0028](0028-headless-ui-state-machine.md),
  [ADR-0051](0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md),
  [ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md)
- [Compiled and runtime themes](../architecture/compiled-and-runtime-themes.md),
  [UI projection](../architecture/ui-projection.md)
- #1764, #1771
