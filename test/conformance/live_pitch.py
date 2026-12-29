import json
import pathlib
import sys
import tempfile

from evidence_playback import (AUDIO_CAPTURE_NAME, LOG_NAME, PLAYER_OUTPUT_NAME,
                               HarnessError, player_command, resolve_clip,
                               run_player)
from rules_audio_switch import FRAME, SAMPLE_RATE, align_capture, tone

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools" / "conformance"))
from ll_hls_origin import LowLatencyOrigin


CLIP = "hls-discontinuity-generated"
TONE_HZ = 440
CATCH_UP_RATE_MILLIONTHS = 1_030_000
WINDOWS_PER_SECOND = 4
WINDOW_FRAMES = SAMPLE_RATE // WINDOWS_PER_SECOND


class ToneOrigin(LowLatencyOrigin):
    def media_body(self, path):
        body = super().media_body(path)
        if body is not None and self._pacer is None:
            self.start_pacing(1.0)
        return body


def catch_up_windows(spans, capture):
    if any(span["sample_rate"] != SAMPLE_RATE for span in spans):
        raise ValueError("rendered audio was not 48 kHz")
    samples = align_capture(capture, sum(span["frames"] for span in spans))
    offset = window_start = 0
    for span in spans:
        frames = span["frames"]
        end = offset + frames
        duration = span.get("duration_us", 0)
        if abs(duration * SAMPLE_RATE - frames * CATCH_UP_RATE_MILLIONTHS) > SAMPLE_RATE:
            window_start = end
        while window_start + WINDOW_FRAMES <= end:
            window_end = window_start + WINDOW_FRAMES
            pcm = samples[window_start * FRAME.size:window_end * FRAME.size]
            yield tone(FRAME.iter_unpack(pcm), WINDOWS_PER_SECOND)
            window_start = window_end
        offset = end


def check_pitch(records, capture):
    if not any(record["kind"] == "live" and record["trigger"] == "playing"
               for record in records):
        raise ValueError("the player never started a live presentation")
    spans = [record for record in records if record["kind"] == "audio_rendered"]
    windows = list(catch_up_windows(spans, capture))
    if len(windows) < 2:
        rates = sorted({record.get("rate_millionths") for record in records
                        if record["kind"] == "clock" and "rate_millionths" in record})
        raise ValueError(f"only {len(windows)} quarter-second windows at 1.03×; "
                         f"{len(spans)} rendered spans, clock rates in ppm: {rates}")
    if any(abs(channel - TONE_HZ) > 5 for window in windows for channel in window):
        raise ValueError(f"expected {TONE_HZ} Hz at 1.03×, measured {windows} Hz")
    return windows


def run(assets, player, directory):
    directory = directory.resolve()
    playlist = resolve_clip(assets, CLIP)
    segments = [(playlist.parent / line).read_bytes()
                for line in playlist.read_text().splitlines()
                if line and not line.startswith("#")]
    evidence = directory / LOG_NAME
    output = directory / PLAYER_OUTPUT_NAME
    capture = directory / AUDIO_CAPTURE_NAME
    settings = ["hls.live.start_offset_ms=5500", "live.target_latency_ms=3000",
                "live.low_latency.enabled=false"]
    with ToneOrigin(segments, history_segments=0, can_skip=False,
                    can_block_reload=False) as origin:
        origin.publish(3 * origin.parts_per_segment)
        command = player_command(player, evidence, None, settings, origin.url())
        failure = run_player(command, output, 30, audio_capture=capture)
    if failure:
        raise HarnessError(f"{failure}\n{output.read_text(errors='replace')}")
    records = [json.loads(line) for line in evidence.read_text().splitlines()]
    windows = check_pitch(records, capture.read_bytes())
    print(f"{len(windows)} windows at 1.03× matched {TONE_HZ} Hz: {windows}")


def main(assets, player):
    with tempfile.TemporaryDirectory() as scratch:
        try:
            run(assets, player, pathlib.Path(scratch))
        except (HarnessError, OSError, ValueError) as error:
            print(f"Live pitch: {error}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
