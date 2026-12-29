import argparse
import pathlib
import subprocess
import sys
import tempfile

from evidence_playback import HarnessError, LoopbackServer, SOFTWARE_DECODING


def play(player, server, playlist):
    key_gets = server.get_count("key.bin")
    result = subprocess.run(
        [player, "--headless", "--set", SOFTWARE_DECODING, server.url(playlist)],
        capture_output=True, text=True, check=False, timeout=60,
    )
    if server.get_count("key.bin") <= key_gets:
        raise HarnessError(f"player did not fetch the fixture key:\n{result.stderr}")
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("generator")
    parser.add_argument("player")
    args = parser.parse_args()

    try:
        with tempfile.TemporaryDirectory(prefix="lux-hls-wrong-key-") as directory:
            root = pathlib.Path(directory)
            playlist = root / "hls-aes128.m3u8"
            subprocess.run(["bash", args.generator, str(playlist)], check=True, timeout=60)
            with LoopbackServer(root) as server:
                correct = play(args.player, server, playlist.name)
                if correct.returncode != 0:
                    raise HarnessError(
                        f"correct key did not reach playback end (exit {correct.returncode}):\n"
                        f"{correct.stderr}"
                    )
                (root / "key.bin").write_bytes(b"fedcba9876543210")
                wrong = play(args.player, server, playlist.name)
                if (wrong.returncode != 14
                        or "LUX-3001: Media data is corrupt" not in wrong.stderr.splitlines()):
                    raise HarnessError(
                        f"expected startup MediaError with LUX-3001 (got exit {wrong.returncode}):\n"
                        f"{wrong.stderr}"
                    )
    except (OSError, HarnessError, subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        return 1
    print("Correct key reached playback end. Wrong key raised MediaError with LUX-3001.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
