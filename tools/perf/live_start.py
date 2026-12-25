import contextlib
import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "live_acceptance"))

import live_frame_latency
from live_acceptance import CheckFailed

PLAY_MS = 1000


class LiveStartError(Exception):
    pass


def write_scenario(directory):
    steps = [{"do": "play"},
             {"after": {"event": "playing"}, "do": "play"},
             {"after": {"ms": PLAY_MS}, "do": "quit"}]
    path = Path(directory) / "live-start.json"
    path.write_text(json.dumps({"schema": 1, "steps": steps}) + "\n", encoding="utf-8")
    return path


@contextlib.contextmanager
def origin(opener=live_frame_latency.hls_origin):
    with tempfile.TemporaryDirectory(prefix="lux-live-start-") as logs:
        try:
            with opener(Path(logs)) as url:
                yield url
        except CheckFailed as error:
            raise LiveStartError(f"the local live HLS origin failed: {error}") from error
