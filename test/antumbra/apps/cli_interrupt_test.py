import json
import pathlib
import signal
import subprocess
import sys
import tempfile
import threading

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
    return 0


if __name__ == "__main__":
    sys.exit(main())
