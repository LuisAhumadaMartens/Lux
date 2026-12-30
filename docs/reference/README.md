# Reference

Reference pages document generated resources and API contracts. Where a page is generated, its generator owns it, so
never edit it by hand ([ADR-0022](../adr/0022-documentation-site-and-api-reference.md)).

| Reference | Source | Status |
|-----------|--------|--------|
| [Error catalogue](error-catalogue.md) | `errors/catalogue.toml`, through `tools/errors/generate.py` | Published |
| [Events reference](events.md) | The C ABI schema `tools/settings/abi/schema.toml`, through `tools/settings/generate.py --profile abi` | Published |
| [UI string catalogue](ui-strings.md) | `ui/strings.json`, through `tools/ui/generate_catalogue.py` | Partial: desktop formatting; native consumers pending |
| [HTMLMediaElement conformance](html-media-element-conformance.md) | `umbra/player/conformance.toml`, through `tools/api_conformance/generate.py` | Published |
| [URL-player emulation](url-player-emulation.md) | `umbra/player/url_player_emulation.toml`, through `tools/url_player_emulation/generate.py` | Published |
| [Settings reference](settings/README.md) | The settings schema ([ADR-0017](../adr/0017-settings-schema-and-configuration.md)), through `tools/settings/generate.py` | Published |
| [Settings ownership](../architecture/settings-ownership.md) | The player settings schema and theme manifest, classified under [ADR-0106](../adr/0106-keep-player-policy-in-settings-and-presentation-in-the-theme.md) | Migration inventory |
| [Theme format](theme-format.md) | The schema and contract in `design/contract/`, through `tools/design/generate_theme_reference.py` | Contract reference |
| [Caption styles](caption-styles.md) | The schema, the bundled style and the cases in `captions/`, checked by `tools/design/check_caption_styles.py` | Format and resolution; registration functions and renderers pending |
| C++ API reference: Umbra and the C ABI | Installed public headers and the sidecars in `docs/api/cpp/`, through Doxygen | Published at `/api/cpp/` on the site by #63 |
| [TypeScript API reference](https://lux.cat/api/typescript/) | The web SDK's public declarations and sidecars, through an in-tree generator | Published with the site |
| Kotlin and Swift API references | Each SDK's public declarations and sidecars | Planned at `/api/kotlin/` and `/api/swift/` in M6 and M7 |

The documentation site lists every page in this directory under **Reference**, so generated pages appear in its
navigation without further changes. API references are separate HTML trees that the Pages workflow adds to the
site; see [CONTRIBUTING.md](../../CONTRIBUTING.md#documentation-site).
