# Dependency audit

This audit lists every direct dependency of the repository as of 2026-12-14 and records whether Lux keeps it or
replaces it with its own code. The rule it applies is [ADR-0059](adr/0059-justify-each-dependency-against-an-internal-implementation.md):
a dependency stays only when it is clearly better than what Lux would write, or when it is actively and continuously
improved upstream. Licence eligibility is a separate question, settled by
[ADR-0014](adr/0014-dependency-and-licensing-policy.md) and recorded in [`THIRD_PARTY.md`](../THIRD_PARTY.md).
Security scanning is described in [Dependency security](dependency-security.md).

Transitive weight counts installed packages: the vcpkg closure from `THIRD_PARTY.md`, and for npm and pnpm the
packages in the lockfile closure of that dependency, with the number reached through no other direct dependency in
brackets. Maintenance notes record what the upstream project showed when it was checked; they are a reason for the
decision, not a guarantee.

## Native libraries (vcpkg)

| Dependency | Used for | Maintenance | Transitive weight | Decision |
|------------|----------|-------------|-------------------|----------|
| Abseil | Status, strings, containers and time across the engine (ADR-0009) | Google, regular long-term-support releases | Itself | Keep: continuously improved and the engine's base library |
| SheenBidi | Unicode bidirectional algorithm for text layout | Releases continue (3.0.0 pinned), CI on Linux, macOS and Windows | Itself | Keep: a conforming UBA tracks each Unicode release, which an internal version would also have to do |
| libunibreak | UAX #14 line breaking and UAX #29 word breaking | Tracks Unicode releases (Unicode 17.0 support) | Itself | Keep: as with SheenBidi, the Unicode data upkeep is the work |
| curl (with nghttp2, OpenSSL, zlib) | Desktop HTTP transport with HTTP/2 and TLS | Each continuously released and security-maintained | 4 packages on desktop | Keep: named in the policy as clearly better |
| FFmpeg | Desktop demux and decode fallback (ADR-0014 narrowed build) | Continuously improved | Itself plus the `ffmpeg-bin2c` build tool | Keep: named in the policy |
| dav1d | Desktop AV1 decode | VideoLAN, continuously improved | Itself | Keep: named in the policy |
| libsrt | Desktop `srt://` source (#230, ADR-0027) | Haivision, released several times a year and security-maintained | Itself (OpenSSL is already in the closure) | Keep: SRT's retransmission, encryption and handshake are a protocol stack that an internal version would have to match and interoperate with; ADR-0014 reviews it per version |
| OpenType Sanitizer (with woff2 and Brotli) | Checks every bundled theme font before a text stack sees it, and decodes WOFF2 (#1753, ADR-0069) | Release 9.3.0 in August 2026; it guards web fonts in two browsers | 3 packages on desktop | Keep: a font sanitiser is not something to write internally; the ADR records why |
| FreeType, HarfBuzz | Desktop UI glyph rasterising and shaping | Both continuously released | 2 packages | Keep: clearly better than an internal rasteriser or shaper |
| SDL3, SDL_shadercross (with ALSA, DXC, SPIRV-Cross and SPIRV-Headers) | Desktop window, audio, input, GPU and shader translation | Continuously improved | SDL3 plus 5 build or runtime packages | Keep: named in the policy |
| GoogleTest, Google Benchmark | Unit tests and benchmarks | Google, continuously improved | 2 packages, tests only | Keep: continuously improved |
| vcpkg helper ports, Meson, pkgconf | Build helpers that the other ports need | Maintained with vcpkg and upstream | Build tools only | Keep: the other ports require them |

## Bundled assets

| Dependency | Used for | Maintenance | Transitive weight | Decision |
|------------|----------|-------------|-------------------|----------|
| Inter Regular 4.1 | Desktop UI font | Upstream releases continue | One font file | Keep: a typeface is not something Lux would write |
| doxygen-awesome-css | Theme for the generated C++ API reference | Tracks current Doxygen releases (up to 1.18) | Vendored CSS | Keep: continuously improved; revisit if the reference moves to the site's own styles |

## Site and web tooling (npm and pnpm)

| Dependency | Used for | Maintenance | Transitive weight | Decision |
|------------|----------|-------------|-------------------|----------|
| Astro, Starlight, `@astrojs/markdown-remark` | Documentation site | Continuously released | 434 packages for Starlight (70 of its own); Astro and the Markdown package add none beyond it | Keep: named in the policy |
| Playwright | Site browser tests and diagram rendering | Microsoft, continuously released | 2 packages | Keep: named in the policy |
| rehype-mermaid | Renders the Mermaid diagrams in five documents at build time | Maintained | 149 packages (119 of its own, about a fifth of the site lockfile) | Keep for now: a diagram renderer is not reasonable to write; reconsider if the diagrams move to committed SVG |
| axe-core | Accessibility checks of the player element | Deque, continuously released | Itself | Keep: continuously improved rule set |
| TypeScript | Type checks in the site, design tokens, and web type declarations. The JavaScript compiler API parses declarations for the site reference and the explicit `any` check | Microsoft, continuously released | Pinned compiler and parser packages for build and test tooling | Keep |
| Stylelint | Lints the generated token sheet and the player element style sheet | Continuously released | 53 packages in `tools/design` with the configs below | Keep: its property, function and unit tables stay current upstream |
| stylelint-config-standard | Style preset extended by the token sheet config only | Maintained | 2 packages | **Replaced** by explicit rules in `tools/design/stylelint.config.json`: [#1350](https://github.com/LuisAhumadaMartens/Lux/issues/1350) |

## Python

| Dependency | Used for | Maintenance | Transitive weight | Decision |
|------------|----------|-------------|-------------------|----------|
| PyYAML | Reading workflows, lockfiles and inventories in `tools/ci` and repository scripts | Releases continue | Itself | Keep: full YAML parsing of GitHub workflows is beyond `yaml_subset`, which covers only the conformance manifest |

## CI tools and actions

| Dependency | Used for | Maintenance | Transitive weight | Decision |
|------------|----------|-------------|-------------------|----------|
| LLVM (clang, clang-tidy, clang-format) | Builds, lint and formatting | Continuously released | Pinned release archive or packages | Keep |
| Doxygen | C++ API reference | Continuously released | Pinned release archive | Keep |
| Kotlin compiler | Android binding checks | JetBrains, continuously released | Pinned release archive | Keep |
| pnpm | Site package manager | Continuously released | Pinned release archive | Keep |
| OSV-Scanner | Dependency vulnerability scans | Google, continuously released | Pinned release archive | Keep |
| livesim2 (BSD-3-Clause) | Live DASH origin with a moving window for the [live acceptance](testing.md#live-acceptance) job | DASH Industry Forum, regular releases (v1.15.3 from October 2026 pinned) | A Go module graph of 249 modules, built from source on the CI runner only | Keep: a DASH-IF reference origin whose window, clocks and URL options Lux would otherwise have to write and keep conformant |
| mediamtx (MIT) | Live HLS origin fed by FFmpeg for the [live acceptance](testing.md#live-acceptance) job | Continuously released (v1.22.1 from December 2026 pinned) | A Go module graph of 153 modules, built from source on the CI runner only | Keep: continuously improved, and a real segmenting origin is the point of the test |
| actionlint, typos, lychee, Vale with the Google style | Workflow, spelling, link and prose checks | Continuously released | Pinned release archives | Keep: each is clearly better than an internal checker |
| Homebrew and Ubuntu packages (CMake, Ninja, NASM, pkg-config, Autotools, X11, Wayland, Vulkan, FFmpeg command-line tools) | Build hosts and test media tools | Distribution maintained | Runner packages | Keep |
| `actions/*` (checkout, cache, artefacts, setup-node, setup-java, Pages) and `github/codeql-action` | Workflow plumbing and code scanning | GitHub, continuously released | Pinned by commit | Keep |
| ilammy/msvc-dev-cmd | Loaded the MSVC x64 environment for the two Windows jobs | No tagged releases on its repository page | Pinned by commit; ran third-party code with the workflow token | **Replaced** by [`tools/ci/msvc_env.py`](../tools/ci/msvc_env.py) ([#1351](https://github.com/LuisAhumadaMartens/Lux/issues/1351)) |

The Swift consumer package and the Android bindings have no third-party dependencies, and the repository has no
git submodules or Gradle builds.

## Follow-up order

1. [#1350](https://github.com/LuisAhumadaMartens/Lux/issues/1350): drop `stylelint-config-standard` (done).
2. [#1351](https://github.com/LuisAhumadaMartens/Lux/issues/1351): replace `ilammy/msvc-dev-cmd` (done).

Repeat this audit when a dependency is added, and at least before each release.
