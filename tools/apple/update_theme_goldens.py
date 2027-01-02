import argparse
import json
import os
import pathlib
import re
import subprocess
import tempfile

from build_xcframework import official_themes


ROOT = pathlib.Path(__file__).resolve().parents[2]
SELECTOR = "LuxConsumerTests/LuxThemeGoldenTests/testOfficialThemeGoldens"


def expected_names():
    state = json.loads((ROOT / "test/fixtures/themes/golden_state.json").read_text())
    themes = official_themes(ROOT)["themes"]
    return {f"theme_{theme['path']}_{layout}_{scheme}.png"
            for theme in themes for layout in state["frames"] for scheme in theme["schemes"]}


def exported_frames(directory):
    records = json.loads((directory / "manifest.json").read_text())
    names = expected_names()
    frames = {}
    for record in records:
        for attachment in record["attachments"]:
            suggested_name = attachment["suggestedHumanReadableName"]
            filename = attachment["exportedFileName"]
            name = re.sub(r"_\d+_[0-9a-fA-F-]{36}(?=\.png$)", "", suggested_name)
            if name not in names:
                continue
            if name in frames or pathlib.Path(filename).name != filename or not filename.endswith(".png"):
                raise ValueError(f"Invalid or duplicate attachment for {name}")
            frames[name] = (directory / filename).read_bytes()
    if frames.keys() != names:
        raise ValueError(f"Missing screenshot attachments: {', '.join(sorted(names - frames.keys()))}")
    return frames


def main():
    parser = argparse.ArgumentParser(description="Update the SwiftUI official-theme screenshot references.")
    parser.add_argument("--destination", required=True, help="An xcodebuild iOS Simulator destination")
    args = parser.parse_args()
    apple = ROOT / "build/apple"
    golden = ROOT / "test/fixtures/apple_theme/golden"
    environment = dict(os.environ, TEST_RUNNER_LUX_UPDATE_THEME_GOLDENS="1")
    with tempfile.TemporaryDirectory(prefix="lux-apple-goldens-") as temporary:
        result = pathlib.Path(temporary) / "Goldens.xcresult"
        exported = pathlib.Path(temporary) / "attachments"
        subprocess.run([
            "xcodebuild", "test", "-scheme", "LuxConsumer-Package", "-destination", args.destination,
            "-parallel-testing-enabled", "NO", "-jobs", "3", "-derivedDataPath", str(apple / "GoldenDerivedData"),
            "-resultBundlePath", str(result), f"-only-testing:{SELECTOR}",
        ], cwd=apple / "swiftpm-consumer", env=environment, check=True)
        subprocess.run([
            "xcrun", "xcresulttool", "export", "attachments", "--path", str(result),
            "--output-path", str(exported),
        ], check=True)
        frames = exported_frames(exported)
        golden.mkdir(parents=True, exist_ok=True)
        for name, png in sorted(frames.items()):
            (golden / name).write_bytes(png)


if __name__ == "__main__":
    main()
