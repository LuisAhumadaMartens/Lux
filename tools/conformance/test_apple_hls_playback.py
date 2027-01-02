import array
import contextlib
import io
import json
import os
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

import apple_hls_playback
import assets
import check
import evidence
import manifest

MASTER = b"""#EXTM3U
#EXT-X-VERSION:6
#EXT-X-INDEPENDENT-SEGMENTS
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aud1",NAME="en",DEFAULT=YES,URI="a1/prog_index.m3u8"
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aud2",NAME="en",DEFAULT=YES,URI="a2/prog_index.m3u8"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="sub1",NAME="en",URI="s1/prog_index.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=1000,CODECS="avc1.64001e,mp4a.40.2",AUDIO="aud1",SUBTITLES="sub1"
v1/prog_index.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2000,CODECS="avc1.64001e,ac-3",AUDIO="aud2",SUBTITLES="sub1"
v1/prog_index.m3u8
#EXT-X-I-FRAME-STREAM-INF:BANDWIDTH=100,URI="v1/iframe_index.m3u8"
"""
BASE = "https://cdn.example/path/master.m3u8"


def record(kind, time, **fields):
    return json.dumps({"t": time, "kind": kind, "ticket": 1, **fields})


def evidence_log(events=("playing",), video=(0, 7_000_000), audio=(0, 7_000_000), extra=()):
    lines = [json.dumps({"kind": "header", "schema": 1, "producer": "test"}),
             record("port_attached", 1, port_api=1)]
    time = 2
    for event in events:
        time += 1
        lines.append(record("media_event", time, event=event, current_time_us=0))
    for pts in video:
        time += 1
        lines.append(record("video_presented", time, track=1, pts_us=pts))
    for pts in audio:
        time += 1
        lines.append(record("audio_rendered", time, track=2, pts_us=pts, duration_us=7_000_000,
                            frames=336_000, sample_rate=48_000))
    for kind, fields in extra:
        time += 1
        lines.append(record(kind, time, **fields))
    return "\n".join(lines) + "\n"


class VariantManifests(unittest.TestCase):
    def test_every_variant_pairs_with_its_own_audio_group(self):
        variants = apple_hls_playback.variant_manifests(BASE, MASTER)
        self.assertEqual([name for name, _ in variants],
                         ["v1/prog_index.m3u8 (aud1)", "v1/prog_index.m3u8 (aud2)"])
        first = variants[0][1].decode()
        self.assertIn('URI="https://cdn.example/path/a1/prog_index.m3u8"', first)
        self.assertNotIn("a2/", first)
        self.assertTrue(first.endswith("https://cdn.example/path/v1/prog_index.m3u8\n"))
        self.assertIn("#EXT-X-INDEPENDENT-SEGMENTS", first)

    def test_subtitle_renditions_stay_declared_for_every_variant(self):
        for _, playlist in apple_hls_playback.variant_manifests(BASE, MASTER):
            self.assertIn('URI="https://cdn.example/path/s1/prog_index.m3u8"', playlist.decode())

    def test_media_type_can_follow_a_quoted_attribute_with_a_comma(self):
        master = MASTER.replace(b'TYPE=AUDIO,GROUP-ID="aud1",NAME="en"',
                                b'NAME="English, main",GROUP-ID="aud1",TYPE=AUDIO')
        _, playlist = apple_hls_playback.variant_manifests(BASE, master)[0]
        self.assertIn(b'NAME="English, main",GROUP-ID="aud1",TYPE=AUDIO', playlist)
        self.assertIn(b'URI="https://cdn.example/path/a1/prog_index.m3u8"', playlist)

    def test_a_missing_audio_group_is_reported(self):
        master = MASTER.replace(b'AUDIO="aud2"', b'AUDIO="gone"')
        with self.assertRaisesRegex(assets.AssetError, "no declared audio group"):
            apple_hls_playback.variant_manifests(BASE, master)

    def test_a_variant_without_a_playlist_line_is_reported(self):
        master = b'#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="a",URI="x.m3u8"\n' \
                 b'#EXT-X-STREAM-INF:BANDWIDTH=1,AUDIO="a"\n'
        with self.assertRaisesRegex(assets.AssetError, "no media playlist reference"):
            apple_hls_playback.variant_manifests(BASE, master)

    def test_a_playlist_that_is_not_hls_is_rejected(self):
        with self.assertRaisesRegex(assets.AssetError, "expected an HLS master"):
            apple_hls_playback.variant_manifests(BASE, b"<html></html>")
        with self.assertRaisesRegex(assets.AssetError, "no variants"):
            apple_hls_playback.variant_manifests(BASE, b"#EXTM3U\n")

    def test_references_must_resolve_to_https(self):
        master = MASTER.replace(b"v1/prog_index.m3u8", b"http://cdn.example/v1.m3u8", 1)
        with self.assertRaisesRegex(assets.AssetError, "HTTPS"):
            apple_hls_playback.variant_manifests(BASE, master)


class PlaybackEvidence(unittest.TestCase):
    def setUp(self):
        self.expectation = evidence.read_expectation(
            apple_hls_playback.EXPECTATION.read_text(encoding="utf-8"))
        self.checks = check.load_checks()

    def check_log(self, log):
        return apple_hls_playback.check_playback(evidence.read_log(log), self.expectation, self.checks)

    def test_playback_spanning_the_first_segment_boundary_is_accepted(self):
        log = evidence_log(extra=[("video_dropped", {"track": 1, "pts_us": 1, "reason": "late"})])
        self.assertIn("2 frames presented, 1 dropped", self.check_log(log))

    def test_an_error_event_fails(self):
        with self.assertRaisesRegex(assets.AssetError, "reported an error"):
            self.check_log(evidence_log(events=("playing", "error")))

    def test_playback_that_never_started_fails(self):
        with self.assertRaisesRegex(assets.AssetError, "did not start"):
            self.check_log(evidence_log(events=("loadedmetadata",)))

    def test_lost_records_fail(self):
        with self.assertRaisesRegex(assets.AssetError, "C0 failed"):
            self.check_log(evidence_log(extra=[("lost", {"count": 3})]))

    def test_rebuffering_is_reported_if_playback_continued(self):
        self.assertIn("C11 failed", self.check_log(evidence_log(events=("playing", "waiting", "playing"))))

    def test_an_audio_gap_is_reported_if_playback_continued(self):
        gap = [("audio_rendered", {"track": 2, "pts_us": 7_500_000, "duration_us": 21_333,
                                   "frames": 1024, "sample_rate": 48_000})]
        self.assertIn("C7 failed", self.check_log(evidence_log(audio=(0,), extra=gap)))

    def test_video_that_stops_before_the_boundary_fails(self):
        with self.assertRaisesRegex(assets.AssetError, "video_presented"):
            self.check_log(evidence_log(video=(0, 5_000_000)))

    def test_audio_that_never_starts_fails(self):
        with self.assertRaisesRegex(assets.AssetError, "audio_rendered"):
            self.check_log(evidence_log(audio=()))

    def test_media_that_starts_after_the_boundary_fails(self):
        with self.assertRaisesRegex(assets.AssetError, "audio_rendered"):
            self.check_log(evidence_log(audio=(6_200_000, 7_000_000)))


FAKE_PLAYER = """#!{python}
import pathlib
import sys
import urllib.request

arguments = dict(zip(sys.argv[2:-1:2], sys.argv[3:-1:2]))
playlist = urllib.request.urlopen(sys.argv[-1], timeout=10).read()
if b"broken" in playlist:
    sys.exit("LUX-3001 broken variant")
pathlib.Path(arguments["--evidence"]).write_text({log!r}, encoding="utf-8")
"""


@unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
class PlayingVariants(unittest.TestCase):
    def play(self, variants):
        with tempfile.TemporaryDirectory() as directory:
            player = pathlib.Path(directory) / "player"
            player.write_text(FAKE_PLAYER.format(python=sys.executable, log=evidence_log()),
                              encoding="utf-8")
            player.chmod(0o755)
            output, errors = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                status = apple_hls_playback.play_variants(player, variants)
        return status, output.getvalue(), errors.getvalue()

    def test_each_variant_is_served_to_the_player(self):
        status, output, _ = self.play([("one", b"#EXTM3U\n"), ("two", b"#EXTM3U\n")])
        self.assertEqual(status, 0)
        self.assertIn("one: played, 2 frames presented, 0 dropped", output)
        self.assertIn("2/2 variants played", output)

    def test_one_failing_variant_fails_the_run_and_the_rest_still_play(self):
        status, output, errors = self.play([("bad", b"#EXTM3U\nbroken\n"), ("good", b"#EXTM3U\n")])
        self.assertEqual(status, 1)
        self.assertIn("1/2 variants played", output)
        self.assertIn("bad: lux-cli exited with 1", errors)
        self.assertIn("LUX-3001", errors)


class ExitStatus(unittest.TestCase):
    def run_main(self, environ, network=None):
        arguments = ["apple_hls_playback.py", "lux-cli", "apple-bipbop-advanced-ts-hls"]
        environment = {key: value for key, value in os.environ.items() if key != "LUX_ASSET_OFFLINE"}
        environment.update(environ)
        with mock.patch.object(sys, "argv", arguments), \
                mock.patch.dict(os.environ, environment, clear=True), \
                mock.patch.object(assets.Network, "prefix", side_effect=network), \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(errors := io.StringIO()):
            status = apple_hls_playback.main()
        self.errors = errors.getvalue()
        return status

    def test_offline_mode_skips(self):
        self.assertEqual(self.run_main({"LUX_ASSET_OFFLINE": "1"}), assets.UNAVAILABLE)

    def test_an_unreachable_publisher_skips(self):
        self.assertEqual(self.run_main({}, assets.Unavailable("down")), assets.UNAVAILABLE, self.errors)

    def test_a_publisher_error_status_fails(self):
        self.assertEqual(self.run_main({}, assets.AssetError("404")), 1)

    def test_apple_masters_are_manifest_entries(self):
        ids = apple_hls_playback.FULL_MASTERS
        entries = manifest.select(manifest.load()["entries"], ids=ids, kinds=("remote",))
        self.assertEqual(sorted(entry["id"] for entry in entries), sorted(ids))


class FullPlayback(unittest.TestCase):
    @staticmethod
    def log(*, ended=True, switch=True, alternate=True, early_tail=False,
            end_us=apple_hls_playback.BASIC_DURATION_US):
        rows = [
            ("port_attached", {"port_api": 1}),
            ("media_event", {"event": "playing", "current_time_us": 0}),
            ("rendition", {"track": 1, "index": 0, "pts_us": 0}),
            ("video_presented", {"track": 1, "pts_us": 0}),
            ("audio_rendered", {"track": 2, "pts_us": 0, "duration_us": 20_000}),
            ("rendition", {"track": 2, "index": 1, "pts_us": 4_000_000}),
            ("video_presented", {"track": 1, "pts_us": 7_000_000}),
            ("audio_rendered", {"track": 2, "pts_us": 7_000_000, "duration_us": 20_000}),
            ("audio_rendered", {"track": 2, "pts_us": 14_900_000, "duration_us": 20_000}),
            ("video_presented", {"track": 1, "pts_us": 14_900_000}),
            ("rendition", {"track": 1, "index": int(switch), "pts_us": 15_000_000}),
            ("video_presented", {"track": 1, "pts_us": 15_000_000}),
            ("rendition", {"track": 2, "index": int(alternate), "pts_us": 15_000_000}),
            ("audio_rendered", {"track": 2, "pts_us": 15_000_000, "duration_us": 20_000}),
            ("audio_rendered", {"track": 2, "pts_us": end_us - 20_000, "duration_us": 20_000}),
        ]
        if not early_tail:
            rows.append(("video_presented", {"track": 1, "pts_us": end_us - 20_000}))
        if ended:
            rows.append(("media_event", {"event": "ended", "current_time_us": end_us}))
        return "\n".join([json.dumps({"kind": "header", "schema": 1, "producer": "test"}),
                          *(record(kind, time, **fields)
                            for time, (kind, fields) in enumerate(rows, 1))])

    def verify(self, **options):
        expectation = evidence.read_expectation(
            apple_hls_playback.EXPECTATION.read_text(encoding="utf-8"))
        return apple_hls_playback.check_full_playback(
            evidence.read_log(self.log(**options)), apple_hls_playback.SWITCH_MASTER,
            expectation, check.load_checks())

    def test_records_a_rendered_switch_and_natural_end(self):
        result = self.verify()
        self.assertEqual(result["ended_us"], apple_hls_playback.BASIC_DURATION_US)
        self.assertEqual(result["video_switches"],
                         [{"at_us": 15_000_000, "from": 0, "to": 1, "alternate_audio": [1]}])

    def test_rejects_incomplete_playback_and_unobserved_switches(self):
        for options, message in (({"ended": False}, "never reaches ended"),
                                 ({"end_us": 20_000_000}, "outside the expected"),
                                 ({"end_us": 1_802_000_000}, "outside the expected"),
                                 ({"switch": False}, "no automatic video rendition change"),
                                 ({"alternate": False}, "no alternate audio reached"),
                                 ({"early_tail": True}, "video output stopped")):
            with self.subTest(options=options), self.assertRaisesRegex(assets.AssetError, message):
                self.verify(**options)

    def test_keeps_evidence_and_result_after_timeout(self):
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory)

            def time_out(command, **_):
                self.assertEqual(command[-1], BASE)
                pathlib.Path(command[command.index("--evidence") + 1]).write_text(self.log())
                raise apple_hls_playback.subprocess.TimeoutExpired(command, 1)

            with mock.patch.object(apple_hls_playback.subprocess, "run", side_effect=time_out), \
                    contextlib.redirect_stdout(io.StringIO()):
                status = apple_hls_playback.play_full_master(
                    pathlib.Path("lux-cli"), BASE, apple_hls_playback.SWITCH_MASTER, output)
            self.assertEqual(status, 1)
            self.assertTrue((output / "play.jsonl").exists())
            self.assertEqual(json.loads((output / "result.json").read_text())["status"], "failed")
            steps = json.loads((output / "scenario.json").read_text())["steps"]
            self.assertEqual(steps[-1]["index"], "auto")
            self.assertNotIn("quit", [step["do"] for step in steps])


class BipBopSwitch(unittest.TestCase):
    @staticmethod
    def signal(first_alternate=True, second_alternate=True, last_alternate=False):
        silence = array.array("f", [0]) * 1764
        signal = array.array("f", [0.5]) * 1764
        pcm = bytearray()
        for index in range(35 * 50):
            second = index // 50
            alternate = (10 <= second < 15 and first_alternate or
                         20 <= second < 25 and second_alternate or
                         30 <= second and last_alternate)
            pcm.extend(signal if alternate or index % 50 < 3 else silence)
        return pcm

    def test_uses_the_audio_from_the_sink_across_the_video_switch(self):
        self.assertEqual(apple_hls_playback.check_bipbop_signal(self.signal()), "6%, 100%, 100%, 6%")
        for signal, start in [(self.signal(first_alternate=False), 10),
                              (self.signal(second_alternate=False), 20),
                              (self.signal(last_alternate=True), 30)]:
            with self.subTest(start=start), self.assertRaisesRegex(assets.AssetError, f"at {start}"):
                apple_hls_playback.check_bipbop_signal(signal)

    def test_a_video_interruption_is_visible_even_if_playback_finishes(self):
        log = evidence.read_log(evidence_log(video=(0, 35_000_000)))
        with self.assertRaisesRegex(assets.AssetError, "video interrupted"):
            apple_hls_playback.check_bipbop_video(log)

    def test_the_quality_switch_must_reach_the_video_output(self):
        frames = range(0, 35_000_001, 250_000)
        for new_rendition_presented in (True, False):
            lines = [json.dumps({"kind": "header", "schema": 1, "producer": "test"}),
                     record("rendition", 0, track=1, pts_us=0, index=0, bitrate=400_000)]
            for pts in frames:
                time = pts * 1000 + 2
                if pts == 15_000_000:
                    lines.append(record("media_event", time - 1, event="videotrackschange", current_time_us=pts))
                if pts == 18_000_000 and new_rendition_presented:
                    lines.append(record("rendition", time - 1, track=1, pts_us=pts, index=1, bitrate=900_000))
                lines.append(record("video_presented", time, track=1, pts_us=pts))
            if not new_rendition_presented:
                lines.append(record("rendition", time + 1, track=1, pts_us=18_000_000, index=1, bitrate=900_000))
            log = evidence.read_log("\n".join(lines) + "\n")
            with self.subTest(new_rendition_presented=new_rendition_presented):
                if new_rendition_presented:
                    apple_hls_playback.check_bipbop_video(log)
                else:
                    with self.assertRaisesRegex(assets.AssetError, "no change from video rendition 0 to 1"):
                        apple_hls_playback.check_bipbop_video(log)


if __name__ == "__main__":
    unittest.main()
