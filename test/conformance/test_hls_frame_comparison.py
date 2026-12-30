import contextlib
import io
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import hls_frame_comparison
from evidence_playback import HarnessError


NAME = "hls-aes128-frame-comparison"
EXPLICIT_IV = "IV=0x9876543210abcdef0123456789fedcba"
PLAYER = """
import hashlib
import pathlib
import sys
import urllib.request

mode = {mode!r}
arguments = sys.argv[1:]
required = ["--headless", "--set", "decode.prefer_hardware=never",
            "playback.sync.keyframe_skip_lag_ms=3600000",
            "decode.dropped_frames.max_percent=100"]
if any(argument not in arguments for argument in required):
    sys.exit(2)
url = arguments[-1]
base, name = url.rsplit("/", 1)
lines = []
segment = 0
for line in urllib.request.urlopen(url).read().decode().splitlines():
    if line.startswith("#EXT-X-KEY:"):
        if mode != "no-key":
            urllib.request.urlopen(base + "/" + line.split('URI="')[1].split('"')[0]).read()
    elif line and not line.startswith("#"):
        urllib.request.urlopen(base + "/" + line).read()
        for frame in range(24):
            number = segment * 24 + frame
            picture = b"still" if mode == "still" else str(number).encode()
            if mode == "corrupt" and name.endswith("-key-rotation.m3u8") and number == 50:
                picture = b"corrupt"
            lines.append(f"{{number * 41667}} 320x180 {{hashlib.sha256(picture).hexdigest()}}")
        segment += 1
if mode == "short" and name.endswith("-sequence-iv.m3u8"):
    lines.pop()
controls = ("ignored-explicit-iv", "reused-sequence-iv", "kept-explicit-iv", "ignored-key-rotation")
control = next((control for control in controls if control in name), None)
if control is not None and mode != "blind-to-" + control:
    if control.startswith("ignored"):
        sys.stderr.write("LUX-3001: Media data is corrupt\\n")
        sys.exit(14)
    del lines[48:55]
if mode == "error" and name.endswith("-explicit-iv.m3u8"):
    sys.stderr.write("LUX-3001: Media data is corrupt\\n")
    sys.exit(14)
if mode != "silent":
    capture = arguments[arguments.index("--capture-video-digests") + 1]
    pathlib.Path(capture).write_text("".join(line + "\\n" for line in lines))
"""


def playlist(prefix, keys):
    lines = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:1", "#EXT-X-MEDIA-SEQUENCE:37"]
    for index in range(4):
        if index in keys:
            lines.append(f"#EXT-X-KEY:METHOD=AES-128,{keys[index]}")
        lines += ["#EXTINF:1.000000,", f"{prefix}-{37 + index:03}.ts"]
    return "\n".join([*lines, "#EXT-X-ENDLIST"]) + "\n"


class HlsFrameComparisonTest(unittest.TestCase):
    def setUp(self):
        self.directory = pathlib.Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.directory, ignore_errors=True)
        self.fixture = self.directory / "fixture"
        self.fixture.mkdir()
        key_a = f'URI="{NAME}-key-a.bin"'
        key_b = f'URI="{NAME}-key-b.bin"'
        self.write_playlist("", {})
        self.write_playlist("explicit-iv", {0: f"{key_a},{EXPLICIT_IV}"})
        self.write_playlist("sequence-iv", {0: key_a})
        self.write_playlist("key-rotation", {0: f"{key_a},{EXPLICIT_IV}", 2: key_b})
        for control in hls_frame_comparison.CONTROLS:
            (self.fixture / f"{NAME}-{control}.m3u8").write_text(
                playlist(f"{NAME}-sequence-iv", {0: key_a}), encoding="utf-8")
        for key in ("a", "b"):
            (self.fixture / f"{NAME}-key-{key}.bin").write_bytes(key.encode() * 16)
        self.assets = self.directory / "assets.py"
        self.assets.write_text(f"print({str(self.fixture / (NAME + '.m3u8'))!r})\n",
                               encoding="utf-8")

    def write_playlist(self, variant, keys):
        prefix = f"{NAME}-{variant}" if variant else NAME
        (self.fixture / f"{prefix}.m3u8").write_text(playlist(prefix, keys), encoding="utf-8")
        for index in range(4):
            (self.fixture / f"{prefix}-{37 + index:03}.ts").write_bytes(
                f"{variant} segment {index}".encode())

    def compare(self, mode="match"):
        player = self.directory / "player.py"
        player.write_text(PLAYER.format(mode=mode), encoding="utf-8")
        output = io.StringIO()
        errors = io.StringIO()
        run = subprocess.run

        def launch(command, **kwargs):
            if command[0] == str(player):
                command = [sys.executable, *command]
            return run(command, **kwargs)

        with (contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors),
              mock.patch.object(subprocess, "run", side_effect=launch)):
            status = hls_frame_comparison.main(str(self.assets), str(player))
        return status, output.getvalue(), errors.getvalue()

    def test_passes_when_every_variant_matches_the_clear_frames(self):
        status, output, errors = self.compare()
        self.assertEqual((status, errors), (0, ""))
        self.assertEqual(
            output,
            "96 decoded frames matched the clear playlist for "
            "explicit-iv, sequence-iv, key-rotation. The comparison detected "
            "ignored-explicit-iv, reused-sequence-iv, kept-explicit-iv, ignored-key-rotation.\n")

    def test_fails_when_a_control_reproduces_the_clear_frames(self):
        for control, fault in hls_frame_comparison.CONTROLS.items():
            with self.subTest(control=control):
                status, _, errors = self.compare("blind-to-" + control)
                self.assertEqual(status, 1)
                self.assertIn(f"{NAME}-{control}.m3u8: the comparison cannot detect {fault}",
                              errors)

    def test_rejects_a_fixture_without_a_control(self):
        (self.fixture / f"{NAME}-reused-sequence-iv.m3u8").unlink()
        status, _, errors = self.compare()
        self.assertEqual(status, 1)
        self.assertIn(f"the fixture has no {NAME}-reused-sequence-iv.m3u8", errors)

    def test_reports_the_first_frame_that_differs(self):
        status, _, errors = self.compare("corrupt")
        self.assertEqual(status, 1)
        self.assertIn(f"{NAME}-key-rotation.m3u8: frame 50 differs from the clear frame", errors)

    def test_rejects_a_variant_that_decodes_fewer_frames(self):
        status, _, errors = self.compare("short")
        self.assertEqual(status, 1)
        self.assertIn(f"{NAME}-sequence-iv.m3u8: decoded 95 frames, the clear playlist 96", errors)

    def test_rejects_playback_that_ends_with_an_error(self):
        status, _, errors = self.compare("error")
        self.assertEqual(status, 1)
        self.assertIn(f"{NAME}-explicit-iv.m3u8: playback did not end normally (exit 14)", errors)
        self.assertIn("LUX-3001: Media data is corrupt", errors)

    def test_rejects_a_player_that_never_fetches_the_key(self):
        status, _, errors = self.compare("no-key")
        self.assertEqual(status, 1)
        self.assertIn(f"the player never fetched {NAME}-key-a.bin", errors)

    def test_rejects_a_capture_that_cannot_tell_frames_apart(self):
        status, _, errors = self.compare("still")
        self.assertEqual(status, 1)
        self.assertIn(f"{NAME}.m3u8: every decoded frame has the same digest", errors)

    def test_rejects_a_player_that_writes_no_digests(self):
        status, _, errors = self.compare("silent")
        self.assertEqual(status, 1)
        self.assertIn(f"{NAME}.m3u8: the player wrote no video digests", errors)

    def test_rejects_a_clear_run_with_the_wrong_frame_count(self):
        frame = (0, "320x180", "a" * 64)
        self.assertEqual(hls_frame_comparison.clear_problem([frame] * 72),
                         "decoded 72 of 96 frames")

    def test_rejects_a_variant_with_a_different_segment_count(self):
        prefix = f"{NAME}-sequence-iv"
        shorter = playlist(prefix, {0: f'URI="{NAME}-key-a.bin"'}).replace(
            f"#EXTINF:1.000000,\n{prefix}-040.ts\n", "")
        (self.fixture / f"{prefix}.m3u8").write_text(shorter, encoding="utf-8")
        status, _, errors = self.compare()
        self.assertEqual(status, 1)
        self.assertIn(f"{prefix}.m3u8: 3 segments for 4 clear segments", errors)

    def test_rejects_a_fixture_that_lost_a_case(self):
        cases = (
            ("explicit-iv", "sequence-iv", "expected one key with an explicit IV"),
            ("sequence-iv", "explicit-iv", "expected one key without an IV"),
            ("key-rotation", "explicit-iv", "expected a change of key"),
        )
        clear = self.fixture / f"{NAME}.m3u8"
        for variant, other, message in cases:
            with self.subTest(variant=variant):
                with self.assertRaisesRegex(HarnessError, message):
                    hls_frame_comparison.check_fixture(
                        clear, variant, self.fixture / f"{NAME}-{other}.m3u8")

    def test_rejects_a_variant_whose_segments_are_not_encrypted(self):
        clear = self.fixture / f"{NAME}-037.ts"
        (self.fixture / f"{NAME}-sequence-iv-037.ts").write_bytes(clear.read_bytes())
        status, _, errors = self.compare()
        self.assertEqual(status, 1)
        self.assertIn(f"{NAME}-sequence-iv-037.ts is not encrypted", errors)

    def test_rejects_a_fixture_without_a_variant(self):
        (self.fixture / f"{NAME}-key-rotation.m3u8").unlink()
        status, _, errors = self.compare()
        self.assertEqual(status, 1)
        self.assertIn(f"the fixture has no {NAME}-key-rotation.m3u8", errors)

    def test_rejects_a_clear_playlist_that_declares_a_key(self):
        with self.assertRaisesRegex(HarnessError, "the clear playlist declares a key"):
            hls_frame_comparison.check_fixture(
                self.fixture / f"{NAME}-sequence-iv.m3u8", "sequence-iv",
                self.fixture / f"{NAME}-sequence-iv.m3u8")

    def test_rejects_malformed_and_unordered_digests(self):
        capture = self.directory / "digests.txt"
        digest = "0" * 64
        capture.write_text(f"0 320x180 {digest}\n41667 320x180 short\n", encoding="utf-8")
        with self.assertRaisesRegex(HarnessError, "line 2 of the video digests is malformed"):
            hls_frame_comparison.read_digests(capture, "clip")
        capture.write_text(f"41667 320x180 {digest}\n41667 320x180 {digest}\n", encoding="utf-8")
        with self.assertRaisesRegex(HarnessError, "frame 2 at 41667 us does not follow 41667 us"):
            hls_frame_comparison.read_digests(capture, "clip")

    def test_compares_time_and_size_as_well_as_the_digest(self):
        digest = "0" * 64
        clear = [(0, "320x180", digest), (41667, "320x180", digest)]
        self.assertIsNone(hls_frame_comparison.first_difference(clear, list(clear)))
        self.assertIn("frame 1 differs", hls_frame_comparison.first_difference(
            clear, [clear[0], (41668, "320x180", digest)]))
        self.assertIn("frame 0 differs", hls_frame_comparison.first_difference(
            clear, [(0, "160x90", digest), clear[1]]))
        self.assertEqual(hls_frame_comparison.first_difference(clear, [*clear, (83334, "320x180", digest)]),
                         "decoded 3 frames, the clear playlist 2")


if __name__ == "__main__":
    unittest.main()
