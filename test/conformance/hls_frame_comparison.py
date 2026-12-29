import pathlib
import re
import subprocess
import sys
import tempfile

from evidence_playback import HarnessError, LoopbackServer, SOFTWARE_DECODING, resolve_clip


CLIP = "hls-aes128-frame-comparison-generated"
VARIANTS = ("explicit-iv", "sequence-iv", "key-rotation")
CONTROLS = {
    "ignored-explicit-iv": "an explicit IV that the player ignores",
    "reused-sequence-iv": "one sequence-derived IV reused for every segment",
    "kept-explicit-iv": "an explicit IV kept after the key rotates",
    "ignored-key-rotation": "a key rotation that the player ignores",
}
FRAMES = 96
DIGESTS_NAME = "video-digests.txt"
PLAYER_TIMEOUT_SECONDS = 60
SETTINGS = (SOFTWARE_DECODING, "playback.sync.keyframe_skip_lag_ms=3600000",
            "decode.dropped_frames.max_percent=100")
KEY_TAG = "#EXT-X-KEY:"
KEY_URI = re.compile(r'URI="([^"]+)"')
KEY_IV = re.compile(r"(?:^|,)IV=0[xX][0-9a-fA-F]{32}(?:,|$)")
DIGEST_LINE = re.compile(r"(-?\d+) (\d+x\d+) ([0-9a-f]{64})")


def playlist_resources(playlist):
    segments = []
    keys = []
    for line in playlist.read_text(encoding="utf-8").splitlines():
        if line.startswith(KEY_TAG):
            attributes = line[len(KEY_TAG):]
            uri = KEY_URI.search(attributes)
            if uri is None:
                raise HarnessError(f"{playlist.name}: a key declaration has no URI")
            keys.append((uri.group(1), KEY_IV.search(attributes) is not None))
        elif line and not line.startswith("#"):
            segments.append(line)
    if not segments:
        raise HarnessError(f"{playlist.name}: the playlist lists no segment")
    return segments, keys


def variant_problem(variant, keys):
    explicit = [iv for _, iv in keys]
    if variant == "explicit-iv":
        return None if len(keys) == 1 and all(explicit) else "expected one key with an explicit IV"
    if variant == "sequence-iv":
        return None if len(keys) == 1 and not any(explicit) else "expected one key without an IV"
    if len({uri for uri, _ in keys}) < 2:
        return "expected a change of key"
    return None


def check_fixture(clear, variant, playlist):
    clear_segments, clear_keys = playlist_resources(clear)
    if clear_keys:
        raise HarnessError(f"{clear.name}: the clear playlist declares a key")
    segments, keys = playlist_resources(playlist)
    problem = variant_problem(variant, keys)
    if problem is not None:
        raise HarnessError(f"{playlist.name}: {problem}")
    if len(segments) != len(clear_segments):
        raise HarnessError(f"{playlist.name}: {len(segments)} segments for "
                           f"{len(clear_segments)} clear segments")
    for segment, counterpart in zip(segments, clear_segments):
        if (playlist.parent / segment).read_bytes() == (clear.parent / counterpart).read_bytes():
            raise HarnessError(f"{playlist.name}: {segment} is not encrypted")
    return [*segments, *sorted({uri for uri, _ in keys})]


def read_digests(path, name):
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError as error:
        raise HarnessError(f"{name}: the player wrote no video digests: {error}") from error
    frames = []
    for number, line in enumerate(lines, 1):
        match = DIGEST_LINE.fullmatch(line)
        if match is None:
            raise HarnessError(f"{name}: line {number} of the video digests is malformed: {line!r}")
        frame = (int(match.group(1)), match.group(2), match.group(3))
        if frames and frame[0] <= frames[-1][0]:
            raise HarnessError(f"{name}: frame {number} at {frame[0]} us does not follow "
                               f"{frames[-1][0]} us")
        frames.append(frame)
    return frames


def clear_problem(frames):
    if len(frames) != FRAMES:
        return f"decoded {len(frames)} of {FRAMES} frames"
    if len({digest for _, _, digest in frames}) < 2:
        return "every decoded frame has the same digest"
    return None


def first_difference(clear, encrypted):
    for index, (expected, actual) in enumerate(zip(clear, encrypted)):
        if expected != actual:
            return (f"frame {index} differs from the clear frame: "
                    f"{' '.join(map(str, actual))} instead of {' '.join(map(str, expected))}")
    if len(encrypted) != len(clear):
        return f"decoded {len(encrypted)} frames, the clear playlist {len(clear)}"
    return None


def run_player(player, server, playlist, directory):
    capture = directory / DIGESTS_NAME
    capture.unlink(missing_ok=True)
    command = [str(player), "--headless"]
    for setting in SETTINGS:
        command += ["--set", setting]
    command += ["--capture-video-digests", DIGESTS_NAME, server.url(playlist.name)]
    try:
        result = subprocess.run(command, cwd=directory, capture_output=True, text=True,
                                check=False, timeout=PLAYER_TIMEOUT_SECONDS)
    except subprocess.TimeoutExpired as error:
        raise HarnessError(f"{playlist.name}: playback did not end within "
                           f"{PLAYER_TIMEOUT_SECONDS} s") from error
    return result, capture


def play(player, server, playlist, required, directory):
    before = {name: server.get_count(name) for name in required}
    result, capture = run_player(player, server, playlist, directory)
    if result.returncode != 0:
        raise HarnessError(f"{playlist.name}: playback did not end normally "
                           f"(exit {result.returncode}):\n{result.stderr}")
    unfetched = [name for name in required if server.get_count(name) <= before[name]]
    if unfetched:
        raise HarnessError(f"{playlist.name}: the player never fetched {', '.join(unfetched)}")
    return read_digests(capture, playlist.name)


def detects(player, server, playlist, expected, directory):
    result, capture = run_player(player, server, playlist, directory)
    return result.returncode != 0 or read_digests(capture, playlist.name) != expected


def run(assets, player, directory):
    player = pathlib.Path(player).resolve()
    clear = resolve_clip(assets, CLIP)
    variants = {}
    for variant in VARIANTS:
        playlist = clear.with_name(f"{clear.stem}-{variant}.m3u8")
        if not playlist.is_file():
            raise HarnessError(f"the fixture has no {playlist.name}")
        variants[playlist] = check_fixture(clear, variant, playlist)
    controls = {clear.with_name(f"{clear.stem}-{control}.m3u8"): fault
                for control, fault in CONTROLS.items()}
    for playlist in controls:
        if not playlist.is_file():
            raise HarnessError(f"the fixture has no {playlist.name}")
    with LoopbackServer(clear.parent) as server:
        expected = play(player, server, clear, playlist_resources(clear)[0], directory)
        problem = clear_problem(expected)
        if problem is not None:
            raise HarnessError(f"{clear.name}: {problem}")
        for playlist, required in variants.items():
            difference = first_difference(expected, play(player, server, playlist, required,
                                                         directory))
            if difference is not None:
                raise HarnessError(f"{playlist.name}: {difference}")
        for playlist, fault in controls.items():
            if not detects(player, server, playlist, expected, directory):
                raise HarnessError(f"{playlist.name}: the comparison cannot detect {fault}")
    return len(expected)


def main(assets, player):
    with tempfile.TemporaryDirectory(prefix="lux-hls-frame-comparison-") as scratch:
        try:
            frames = run(assets, player, pathlib.Path(scratch).resolve())
        except (HarnessError, OSError, subprocess.SubprocessError) as error:
            print(f"HLS frame comparison: {error}", file=sys.stderr)
            return 1
    print(f"{frames} decoded frames matched the clear playlist for {', '.join(VARIANTS)}. "
          f"The comparison detected {', '.join(CONTROLS)}.")
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
