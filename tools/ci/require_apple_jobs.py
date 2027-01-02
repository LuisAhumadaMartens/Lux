import json
import os
import sys

GATED_JOBS = ("apple-xcframework", "simulator-matrix", "simulator", "port-tests")


def validation_error(needs):
    run = needs.get("gate", {}).get("outputs", {}).get("run")
    if run not in ("true", "false"):
        return "Missing or invalid Apple gate decision."
    selected = dict.fromkeys(GATED_JOBS, run == "true")
    selected["gate"] = True
    for name in needs.keys() - selected.keys():
        return f"Missing Apple policy for {name}."
    for name, required in selected.items():
        expected = "success" if required else "skipped"
        result = needs.get(name, {}).get("result")
        if result != expected:
            return f"{name} returned {result}, expected {expected}."
    return ""


def main():
    error = validation_error(json.loads(os.environ["APPLE_NEEDS"]))
    if error:
        print(error, file=sys.stderr)
        return 1
    print("Apple job results match the selected CI tier.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
