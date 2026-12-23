#!/usr/bin/env python3
import re
import subprocess
import sys
import time


DELAYS_SECONDS = (30, 60, 120, 240)
REFUSED_DOWNLOAD = re.compile(rb"Received status code (?:429|500|502|503|504) from server")


def run_once(command, output):
    refused = False
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        for line in process.stdout:
            output.write(line)
            output.flush()
            refused = refused or REFUSED_DOWNLOAD.search(line) is not None
    return process.returncode, refused


def run(command, output, delays=DELAYS_SECONDS, sleep=time.sleep):
    for delay in delays:
        status, refused = run_once(command, output)
        if status == 0 or not refused:
            return status
        output.write(f"::warning::A repository refused a download; retrying in {delay} s\n".encode())
        output.flush()
        sleep(delay)
    return run_once(command, output)[0]


def main(arguments):
    if not arguments:
        print("usage: retry_gradle.py COMMAND [ARGUMENT ...]", file=sys.stderr)
        return 2
    return run(arguments, sys.stdout.buffer)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
