import argparse
import base64
import pathlib
import re
import subprocess
import sys
import tempfile

from evidence_playback import HarnessError, LoopbackServer

DEBUG_FLOOR = 1
TRACE_EVENTS = ("I net key_requested", "I net key_received")
LOG_MESSAGES = ("segment key requested", "segment key received")


def key_forms(key):
    hexadecimal = key.hex().encode()
    forms = {"raw bytes": key, "hexadecimal": hexadecimal}
    for name, encode in (("base64", base64.b64encode), ("URL-safe base64", base64.urlsafe_b64encode)):
        forms[name] = encode(key).rstrip(b"=")
    return forms


def leaked_forms(key, capture):
    collapsed = re.sub(rb"0x|[\s,:;\[\]{}\\-]", b"", capture.lower())
    leaked = []
    for name, form in key_forms(key).items():
        if form in capture or (name == "hexadecimal" and form in collapsed):
            leaked.append(name)
    return leaked


def missing_key_activity(logs, trace):
    lines = trace.decode(errors="replace").splitlines()
    if not lines or not lines[0].startswith("log_floor "):
        return ["the trace dump"]
    missing = [event for event in TRACE_EVENTS
               if not any(line.endswith(event) for line in lines)]
    if int(lines[0].split()[1]) <= DEBUG_FLOOR:
        missing += [message for message in LOG_MESSAGES if message.encode() not in logs]
    return missing


def check(key, logs, trace):
    missing = missing_key_activity(logs, trace)
    if missing:
        raise HarnessError(f"the capture shows no key fetch activity: {', '.join(missing)}")
    leaked = leaked_forms(key, logs + b"\n" + trace)
    if leaked:
        raise HarnessError(f"the capture contains the key as {', '.join(leaked)}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("generator")
    parser.add_argument("player")
    args = parser.parse_args()

    try:
        with tempfile.TemporaryDirectory(prefix="lux-hls-key-redaction-") as directory:
            root = pathlib.Path(directory)
            playlist = root / "hls-aes128.m3u8"
            subprocess.run(["bash", args.generator, str(playlist)], check=True, timeout=60)
            key = (root / "key.bin").read_bytes()
            with LoopbackServer(root) as server:
                result = subprocess.run(
                    [args.player, server.url(playlist.name)],
                    capture_output=True, check=False, timeout=60)
                if result.returncode != 0:
                    raise HarnessError(
                        f"playback did not reach its end (exit {result.returncode})")
                if server.get_count("key.bin") == 0:
                    raise HarnessError("the player did not fetch the fixture key")
            check(key, result.stderr, result.stdout)
    except (OSError, HarnessError, subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        return 1
    print("The capture shows the key fetch and no form of the key.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
