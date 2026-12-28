import argparse
import contextlib
import io
import json
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import dash_playback
import evidence
import evidence_playback

SPAN_US = 100_000


def log_of(records):
    lines = [{"schema": 1, "kind": "header", "producer": "umbra"}, *records]
    return evidence.read_log("\n".join(json.dumps(line) for line in lines) + "\n")


def spans(kind, first_us, end_us):
    return [
        {"t": 10_000 + pts, "kind": kind, "ticket": 1, "track": 1, "pts_us": pts,
         "duration_us": SPAN_US, "clock_us": pts}
        for pts in range(first_us, end_us, SPAN_US)]


def ended(at_us):
    return {"t": 9_000_000, "kind": "media_event", "event": "ended", "current_time_us": at_us}


def playback(first_us=0, end_us=2_000_000, audio_only=False):
    records = spans("audio_rendered", first_us, end_us)
    if not audio_only:
        records += spans("video_presented", first_us, end_us)
    return records + [ended(end_us)]


class VerifyPlaybackTest(unittest.TestCase):
    def verify(self, records, audio_only=False, boundary_us=None):
        dash_playback.verify_playback(log_of(records), 2_000_000, audio_only, boundary_us)

    def test_accepts_playback_covering_the_presentation(self):
        self.verify(playback())

    def test_accepts_continuous_output_across_the_period_boundary(self):
        self.verify(playback(), boundary_us=1_000_000)

    def test_accepts_audio_only_playback_without_video_records(self):
        self.verify(playback(audio_only=True), audio_only=True)

    def test_rejects_a_missing_video_track_unless_audio_only(self):
        with self.assertRaisesRegex(evidence_playback.HarnessError, "video_presented"):
            self.verify(playback(audio_only=True))

    def test_rejects_playback_that_never_ends(self):
        with self.assertRaisesRegex(evidence_playback.HarnessError, "did not end"):
            self.verify(playback()[:-1])

    def test_rejects_playback_that_ends_elsewhere(self):
        with self.assertRaisesRegex(evidence_playback.HarnessError, "did not end"):
            self.verify(playback()[:-1] + [ended(1_000_000)])

    def test_rejects_a_stream_that_stops_early(self):
        records = spans("audio_rendered", 0, 2_000_000) + spans("video_presented", 0, 1_000_000)
        with self.assertRaisesRegex(evidence_playback.HarnessError, "video_presented covered"):
            self.verify(records + [ended(2_000_000)])

    def test_rejects_a_stream_that_starts_late(self):
        records = spans("audio_rendered", 0, 2_000_000) + spans("video_presented", 1_000_000, 2_000_000)
        with self.assertRaisesRegex(evidence_playback.HarnessError, "video_presented covered"):
            self.verify(records + [ended(2_000_000)])

    def test_rejects_a_log_that_lost_records(self):
        lost = {"t": 20_000, "kind": "lost", "count": 3}
        with self.assertRaisesRegex(evidence_playback.HarnessError, "lost records"):
            self.verify(playback() + [lost])

    def test_rejects_errors_even_if_ended_is_present(self):
        error = {"t": 20_000, "kind": "media_event", "event": "error"}
        with self.assertRaisesRegex(evidence_playback.HarnessError, "reported an error"):
            self.verify(playback() + [error])

    def test_rejects_a_seek_even_if_the_sinks_cover_the_full_range(self):
        for record in ({"t": 20_000, "kind": "seek"},
                       {"t": 20_000, "kind": "media_event", "event": "seeking"}):
            with self.subTest(record=record):
                with self.assertRaisesRegex(evidence_playback.HarnessError, "sought"):
                    self.verify(playback() + [record])

    def test_rejects_a_frame_refused_by_the_video_sink(self):
        refused = {"t": 20_000, "kind": "video_dropped", "reason": "refused"}
        with self.assertRaisesRegex(evidence_playback.HarnessError, "refused a frame"):
            self.verify(playback() + [refused])

    def test_rejects_an_audio_underrun_during_playback(self):
        underrun = {"t": 1_000_000, "kind": "audio_silence", "ticket": 1, "track": 1,
                    "pts_us": 1_000_000, "frames": 480, "reason": "underrun"}
        with self.assertRaisesRegex(evidence_playback.HarnessError, "ran dry"):
            self.verify(playback() + [underrun])

    def test_accepts_silence_that_is_not_an_underrun_during_playback(self):
        for silence in ({"t": 1_000_000, "reason": "gap"}, {"t": 5_000_000, "reason": "underrun"}):
            with self.subTest(silence=silence):
                self.verify(playback() + [{"kind": "audio_silence", "ticket": 1, "track": 1,
                                           "frames": 480, **silence}])

    def test_rejects_missing_spans_in_either_sink(self):
        for kind in ("audio_rendered", "video_presented"):
            records = [record for record in playback()
                       if not (record["kind"] == kind and record.get("pts_us") == 1_000_000)]
            with self.subTest(kind=kind):
                with self.assertRaisesRegex(evidence_playback.HarnessError, f"{kind} jumped"):
                    self.verify(records, boundary_us=1_000_000)

    def test_requires_video_on_both_sides_even_within_the_end_tolerance(self):
        records = [record for record in playback()
                   if not (record["kind"] == "video_presented" and record.get("pts_us") >= 1_700_000)]
        with self.assertRaisesRegex(evidence_playback.HarnessError, "video_presented did not present"):
            self.verify(records, boundary_us=1_700_000)

    def test_rejects_a_wall_clock_freeze_between_contiguous_frames(self):
        records = playback()
        last_video_frame = records[-2]
        last_video_frame["t"] += dash_playback.MAX_OUTPUT_WAIT_NS
        with self.assertRaisesRegex(evidence_playback.HarnessError, "video_presented stalled"):
            self.verify(records)


class VerifyLivePlaybackTest(unittest.TestCase):
    def verify(self, audio_periods=5, video_periods=5, events=(), video_edit=None):
        period = dash_playback.LIVE_PERIOD_US
        first = 2 * period - SPAN_US
        audio = spans("audio_rendered", first, first + audio_periods * period)
        video = spans("video_presented", first, first + video_periods * period)
        if video_edit is not None:
            video_edit(video)
        playing = {"t": 2, "kind": "media_event", "event": "playing"}
        waiting = {"t": 1, "kind": "media_event", "event": "waiting"}
        return dash_playback.verify_live_playback(log_of([waiting, playing, *audio, *video, *events]))

    def test_accepts_five_boundaries_after_initial_waiting(self):
        self.assertEqual(self.verify(), 5)

    def test_requires_both_sinks_to_cross_five_boundaries(self):
        with self.assertRaisesRegex(evidence_playback.HarnessError, "both sinks crossed 4"):
            self.verify(audio_periods=4)

    def test_rejects_a_drop_at_the_boundary(self):
        with self.assertRaisesRegex(evidence_playback.HarnessError, "jumped .* across boundary"):
            self.verify(video_edit=lambda video: video.pop(1))

    def test_rejects_incomplete_sink_timing(self):
        for field in ("pts_us", "duration_us"):
            with self.subTest(field=field):
                with self.assertRaisesRegex(evidence_playback.HarnessError, "lacks a timestamp"):
                    self.verify(video_edit=lambda video: video[-1].pop(field))

    def test_rejects_a_frozen_picture(self):
        def delay_video(video):
            for record in video[1:]:
                record["t"] += dash_playback.MAX_OUTPUT_WAIT_NS + 1

        with self.assertRaisesRegex(evidence_playback.HarnessError, "video_presented stalled"):
            self.verify(video_edit=delay_video)

    def test_rejects_waiting_after_playing(self):
        with self.assertRaisesRegex(evidence_playback.HarnessError, "waiting after playing"):
            self.verify(events=[{"t": 999_000_000, "kind": "media_event", "event": "waiting"}])

    def test_rejects_port_starvation(self):
        with self.assertRaisesRegex(evidence_playback.HarnessError, "reported starved"):
            self.verify(events=[{"t": 999_000_000, "kind": "player_state", "state": "starved"}])


class KeptRunTest(unittest.TestCase):
    def play(self, output, lines):
        options = argparse.Namespace(
            output=output, live_periods=False, remote=True, duration=1.0,
            audio_only=True, boundary_us=None, player="lux-cli")

        def run_player(command, console, timeout):
            log = pathlib.Path(command[command.index("--evidence") + 1])
            log.write_text("".join(json.dumps(line) + "\n" for line in lines), encoding="utf-8")
            console.write_text("the player output\n", encoding="utf-8")
            return None

        with mock.patch.object(dash_playback, "run_player", run_player):
            with contextlib.redirect_stderr(io.StringIO()):
                dash_playback.play(options, "http://example.invalid/stream.mpd")

    def test_keeps_the_log_and_output_of_a_failed_run(self):
        header = {"schema": 1, "kind": "header", "producer": "umbra"}
        with tempfile.TemporaryDirectory() as directory:
            kept = pathlib.Path(directory) / "dash.stream"
            with self.assertRaisesRegex(evidence_playback.HarnessError, "did not end"):
                self.play(kept, [header])
            self.assertEqual((kept / "lux-cli.log").read_text(encoding="utf-8"),
                             "the player output\n")
            self.assertEqual(json.loads((kept / "log.jsonl").read_text(encoding="utf-8")), header)

    def test_replaces_the_files_of_the_previous_run(self):
        with tempfile.TemporaryDirectory() as directory:
            kept = pathlib.Path(directory)
            (kept / "log.jsonl").write_text("stale", encoding="utf-8")
            (kept / "scenario.json").write_text("stale", encoding="utf-8")
            (kept / "report.json").write_text("other evidence", encoding="utf-8")

            def fail_without_writing(command, console, timeout):
                return "lux-cli exited with status 1"

            options = argparse.Namespace(
                output=kept, live_periods=False, remote=True, duration=1.0,
                audio_only=True, boundary_us=None, player="lux-cli")
            with mock.patch.object(dash_playback, "run_player", fail_without_writing):
                with self.assertRaisesRegex(evidence_playback.HarnessError, "status 1"):
                    with contextlib.redirect_stderr(io.StringIO()):
                        dash_playback.play(options, "http://example.invalid/stream.mpd")
            self.assertFalse((kept / "log.jsonl").exists())
            self.assertFalse((kept / "scenario.json").exists())
            self.assertEqual((kept / "report.json").read_text(encoding="utf-8"),
                             "other evidence")


if __name__ == "__main__":
    unittest.main()
