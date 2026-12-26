# Play from the command line with lux-cli

**Package and product names may change before 1.0.0.** No package is published before then, so there is no Homebrew
formula yet; ADR-0012 reserves the `lux-cli` formula in a `homebrew-lux` tap for the release
([ADR-0041](../adr/0041-releases-and-package-publication.md)). Until then you build the player from a checkout.

`lux-cli` is the desktop reference player. It is a thin program over the public C++ player API, so whatever it does,
your own program can do. This guide builds it and walks through the options you use most. The
[CLI reference](../apps/lux-cli.md) lists every argument, the evidence log and the test suites.

## Build it

Install the prerequisites in the [contributing guide](https://github.com/LuisAhumadaMartens/Lux/blob/main/CONTRIBUTING.md),
then configure and build the release preset with the UI enabled so that the window exists:

```sh
cmake --preset release -DLUX_BUILD_UI=ON -DLUX_BUILD_TESTS=OFF
cmake --build --preset release --target lux-cli
```

The executable is `build/release/antumbra/apps/lux-cli/lux-cli`. Without the UI module the tool still plays
headlessly and rejects windowed playback.

## Play something

```sh
lux-cli movie.mkv
lux-cli https://example.test/stream/master.m3u8
lux-cli --headless --start 30 movie.mp4
```

The source is a local path or a URL. HLS playlists and DASH manifests are detected from their content, so an
extensionless address that a server returns as `text/plain` still plays. Use `--` before a source whose path starts
with `-`.

A window opens with the Antumbra controls. `Space` or `k` toggles playback, `j` and `l` seek, the arrow keys seek or
change the volume, `m` mutes, `f` toggles fullscreen and `Tab` moves focus. `--headless` plays with no window and a
dummy audio output, which is what a server or a test wants.

## Change a setting

Every [setting](../reference/settings/README.md) has a key, a type and a default. List them, then override any of them
with a repeatable `--set`:

```sh
lux-cli --list-settings
lux-cli --headless --set buffer.start_threshold_ms=1500 --set live.target_latency_ms=6000 stream.m3u8
```

Each value is validated against the generated schema before the player starts, and a bad key or value is a usage
error. The settings are applied to the integrator layer, the same layer your program writes with
`Player::settings().Set`.

## Read the result

Playback errors go to standard error with their catalogue code, for example `LUX-1006`, and the exit status says
which kind of failure it was.

| Exit status | Meaning |
|---|---|
| 0 | Playback ended normally |
| 2 | Usage error: an unknown option, a bad value, an unwritable `--evidence` path |
| 3 | A `--scenario` did not complete |
| 11 to 14 | The four `MediaError` codes: aborted, network, decode and source not supported |

To stop a `--headless` run, press Ctrl-C or send it `SIGTERM`. The player writes the rest of the `--evidence` log and
the `--stats` summary, and then ends by that signal, which a shell reports as 130 or 143. A second signal ends it at
once, without either.

`--stats` prints the dropped-frame count, the startup, failure and stall statistics, the latency of each seek and the `timeupdate` summary when playback ends. `--log-level` and `--trace`
turn on diagnostics; the [troubleshooting guide](troubleshooting.md) shows how to use them together with the
evidence log.

## Next

- Stream a live presentation: [HLS, DASH and live](live-streaming.md).
- Show captions: [text and captions](text-and-captions.md).
- Embed the engine in your own program: [C++ with CMake](cpp-cmake.md).
