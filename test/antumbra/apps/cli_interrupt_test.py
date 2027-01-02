import json
import pathlib
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

SCENARIO = """{"schema":1,"steps":[
  {"do":"play"},
  {"after":{"event":"playing"},"do":"pause"}
]}"""


def interrupt_when_audio_opens(command, number, errors):
    process = subprocess.Popen(command, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True)
    watchdog = threading.Timer(60, process.kill)
    watchdog.start()
    try:
        for line in process.stderr:
            errors.append(line)
            if "Audio output opened" in line:
                break
        else:
            raise SystemExit("audio never opened:\n" + "".join(errors))
        process.send_signal(number)
        output, rest = process.communicate()
        errors.append(rest)
        return process.returncode, output
    finally:
        watchdog.cancel()
        process.kill()
        process.wait()


def wait_for_evidence(process, evidence, event, seconds):
    deadline = time.monotonic() + seconds
    needle = f'"event":"{event}"'.encode()
    while not (evidence.exists() and needle in evidence.read_bytes()):
        if time.monotonic() > deadline:
            return False
        try:
            process.wait(timeout=0.05)
            return False
        except subprocess.TimeoutExpired:
            pass
    return True


def kill_a_load_that_never_answers(executable):
    with socket.socket() as server, \
            tempfile.TemporaryDirectory(prefix="lux-cli-kill-") as name:
        server.bind(("127.0.0.1", 0))
        server.listen()
        url = f"http://127.0.0.1:{server.getsockname()[1]}/never.m3u8"
        evidence = pathlib.Path(name) / "evidence.log"
        process = subprocess.Popen(
            [executable, "--headless", "--evidence", str(evidence), url],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            written = wait_for_evidence(process, evidence, "loadstart", 30)
        finally:
            process.kill()
            process.wait()
        if not written:
            raise SystemExit("kill: loadstart never reached the evidence log")


def main():
    executable = str(pathlib.Path(sys.argv[1]).resolve())
    clip = str(pathlib.Path(sys.argv[2]).resolve())
    for number in (signal.SIGINT, signal.SIGTERM):
        signal.signal(number, signal.SIG_DFL)
        with tempfile.TemporaryDirectory(prefix="lux-cli-interrupt-") as name:
            directory = pathlib.Path(name)
            scenario = directory / "pause.json"
            scenario.write_text(SCENARIO, encoding="utf-8")
            evidence = directory / "evidence.log"
            errors = []
            code, output = interrupt_when_audio_opens(
                [executable, "--headless", "--stats", "--scenario",
                 str(scenario), "--evidence", str(evidence), clip],
                number, errors)
            if code != -number:
                raise SystemExit(
                    f"{number.name}: exit {code}\n{output}{''.join(errors)}")
            if "startup_failures=" not in output:
                raise SystemExit(f"{number.name}: no statistics\n{output}")
            log = evidence.read_text(encoding="utf-8")
            if not log.endswith("\n"):
                raise SystemExit(f"{number.name}: the evidence log was cut")
            for line in log.splitlines():
                json.loads(line)
    kill_a_load_that_never_answers(executable)
    return 0


if __name__ == "__main__":
    sys.exit(main())
