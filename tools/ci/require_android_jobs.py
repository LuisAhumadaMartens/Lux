import json
import os
import sys

ALWAYS_JOBS = ("gate",)
ANDROID_JOBS = ("android-aar", "android-smoke", "android-test-build")
EMULATOR_JOBS = ("android-emulator",)
SAMPLE_JOBS = ("android-sample-emulator",)


def validation_error(needs):
    outputs = needs.get("gate", {}).get("outputs", {})
    run = outputs.get("run")
    if run not in ("true", "false"):
        return "Missing or invalid Android gate decision."
    emulator = outputs.get("emulator")
    if emulator not in ("true", "false"):
        return "Missing or invalid Android emulator decision."
    sample = outputs.get("sample")
    if sample not in ("true", "false"):
        return "Missing or invalid Android sample decision."
    selected = dict.fromkeys(ALWAYS_JOBS, True)
    selected.update(dict.fromkeys(ANDROID_JOBS, run == "true"))
    selected.update(dict.fromkeys(EMULATOR_JOBS, run == "true" and emulator == "true"))
    selected.update(dict.fromkeys(SAMPLE_JOBS, run == "true" and sample == "true"))
    for name in needs.keys() - selected.keys():
        return f"Missing Android policy for {name}."
    for name, required in selected.items():
        expected = "success" if required else "skipped"
        result = needs.get(name, {}).get("result")
        if result != expected:
            return f"{name} returned {result}, expected {expected}."
    return ""


def main():
    error = validation_error(json.loads(os.environ["ANDROID_NEEDS"]))
    if error:
        print(error, file=sys.stderr)
        return 1
    print("Android job results match the event, label and changed paths.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
