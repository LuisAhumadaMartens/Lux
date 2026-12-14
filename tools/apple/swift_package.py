import pathlib
import subprocess

MODULE = "LuxConsumer"

SLICES = {
    "ios-arm64": ("iphoneos", "arm64-apple-ios17.0", "ios-arm64"),
    "ios-simulator-arm64": ("iphonesimulator", "arm64-apple-ios17.0-simulator", "ios-arm64-simulator"),
    "tvos-arm64": ("appletvos", "arm64-apple-tvos17.0", "tvos-arm64"),
    "tvos-simulator-arm64": ("appletvsimulator", "arm64-apple-tvos17.0-simulator", "tvos-arm64-simulator"),
}


def module_directory(consumer, slice_name):
    matches = sorted(
        (consumer / "build" / slice_name).glob(f"**/{MODULE}.swiftmodule"),
        key=lambda path: ("Products" not in path.parts, str(path)),
    )
    if not matches:
        raise RuntimeError(f"No {MODULE}.swiftmodule under {consumer / 'build' / slice_name}")
    return matches[0].parent


def compiler_arguments(consumer, slice_name, module_flag="-module-name"):
    sdk_name, triple, framework_slice = SLICES[slice_name]
    sdk_path = subprocess.check_output(
        ["xcrun", "--sdk", sdk_name, "--show-sdk-path"], text=True
    ).strip()
    modules = module_directory(consumer, slice_name)
    framework = consumer / "Frameworks/Lux.xcframework" / framework_slice
    return [
        module_flag, MODULE,
        "-target", triple,
        "-sdk", sdk_path,
        "-I", str(modules),
        "-F", str(modules),
        "-F", str(framework),
    ]


def tool(name):
    return subprocess.check_output(["xcrun", "--find", name], text=True).strip()
