import ctypes
import re
import subprocess
import sys
from pathlib import Path

VIDEOTOOLBOX = "/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox"
CORE_MEDIA = "/System/Library/Frameworks/CoreMedia.framework/CoreMedia"
CORE_FOUNDATION = (
    "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation"
)
AV1_CONFIGURATION = bytes.fromhex("81000c000a0a00000003b4fdf36be601")
FIXTURES = {
    "h264": ("h264_high_bframes.mp4", "h264", b"avc1"),
    "hevc": ("hevc_main_bframes.mp4", "hevc", b"hvc1"),
    "hevc_main10": ("hevc_main10_bframes.mp4", "hevc", b"hvc1"),
    "av1": ("av1_main.mp4", "av1", b"av01"),
    "av1_main10": ("av1_main10.mp4", "av1", b"av01"),
}
SUMMARY = re.compile(
    r"video decoder (?P<decoder>\S+) \(hardware\): "
    r"frames cpu=(?P<cpu>\d+) imported=(?P<imported>\d+) "
    r"mapped=(?P<mapped>\d+) refused=(?P<refused>\d+)"
)
SKIPPED = 77


def hardware_decodes(fourcc):
    library = ctypes.CDLL(VIDEOTOOLBOX)
    library.VTIsHardwareDecodeSupported.argtypes = [ctypes.c_uint32]
    library.VTIsHardwareDecodeSupported.restype = ctypes.c_ubyte
    if library.VTIsHardwareDecodeSupported(int.from_bytes(fourcc, "big")) == 0:
        return False
    return fourcc != b"av01" or creates_av1_session(library)


def creates_av1_session(videotoolbox):
    pointer = ctypes.c_void_p
    foundation = ctypes.CDLL(CORE_FOUNDATION)
    media = ctypes.CDLL(CORE_MEDIA)
    foundation.CFDataCreate.argtypes = [pointer, ctypes.c_char_p, ctypes.c_long]
    foundation.CFDataCreate.restype = pointer
    foundation.CFStringCreateWithCString.argtypes = [
        pointer, ctypes.c_char_p, ctypes.c_uint32]
    foundation.CFStringCreateWithCString.restype = pointer
    foundation.CFDictionaryCreate.argtypes = [
        pointer, ctypes.POINTER(pointer), ctypes.POINTER(pointer),
        ctypes.c_long, pointer, pointer]
    foundation.CFDictionaryCreate.restype = pointer
    foundation.CFRelease.argtypes = [pointer]
    media.CMVideoFormatDescriptionCreate.argtypes = [
        pointer, ctypes.c_uint32, ctypes.c_int32, ctypes.c_int32, pointer,
        ctypes.POINTER(pointer)]
    media.CMVideoFormatDescriptionCreate.restype = ctypes.c_int32
    videotoolbox.VTDecompressionSessionCreate.argtypes = [
        pointer, pointer, pointer, pointer, pointer, ctypes.POINTER(pointer)]
    videotoolbox.VTDecompressionSessionCreate.restype = ctypes.c_int32
    videotoolbox.VTDecompressionSessionInvalidate.argtypes = [pointer]
    key_callbacks = ctypes.addressof(
        ctypes.c_char.in_dll(foundation, "kCFTypeDictionaryKeyCallBacks"))
    value_callbacks = ctypes.addressof(
        ctypes.c_char.in_dll(foundation, "kCFTypeDictionaryValueCallBacks"))
    owned = []

    def keep(value):
        if not value:
            raise OSError("CoreFoundation allocation failed")
        owned.append(value)
        return value

    def single(key, value):
        return keep(foundation.CFDictionaryCreate(
            None, (pointer * 1)(key), (pointer * 1)(value), 1,
            key_callbacks, value_callbacks))

    def constant(library, name):
        return pointer.in_dll(library, name).value

    try:
        configuration = keep(foundation.CFDataCreate(
            None, AV1_CONFIGURATION, len(AV1_CONFIGURATION)))
        atom = keep(foundation.CFStringCreateWithCString(None, b"av1C", 0x08000100))
        extensions = single(
            constant(media,
                     "kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms"),
            single(atom, configuration))
        description = pointer()
        if media.CMVideoFormatDescriptionCreate(
                None, int.from_bytes(b"av01", "big"), 160, 96, extensions,
                ctypes.byref(description)) != 0:
            return False
        keep(description.value)
        specification = single(
            constant(videotoolbox,
                     "kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder"),
            constant(foundation, "kCFBooleanTrue"))
        session = pointer()
        if videotoolbox.VTDecompressionSessionCreate(
                None, description, specification, None, None,
                ctypes.byref(session)) != 0:
            return False
        videotoolbox.VTDecompressionSessionInvalidate(session)
        keep(session.value)
        return True
    finally:
        for value in reversed(owned):
            foundation.CFRelease(value)


def main():
    executable, fixtures, fixture = sys.argv[1], Path(sys.argv[2]), sys.argv[3]
    clip, codec, fourcc = FIXTURES[fixture]
    if not hardware_decodes(fourcc):
        print(f"VideoToolbox has no hardware {codec} decoder")
        return SKIPPED
    result = subprocess.run(
        [
            executable,
            "--headless",
            "--stats",
            "--set",
            "decode.prefer_hardware=always",
            str(fixtures / clip),
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    if result.returncode != 0:
        print(f"lux-cli exited with {result.returncode}", file=sys.stderr)
        return 1
    if "duration_seconds=2.000" not in result.stdout or (
        "timeupdate_last_seconds=2.000" not in result.stdout
    ):
        print("the clip did not play to its end", file=sys.stderr)
        return 1
    summary = SUMMARY.search(result.stderr)
    if summary is None:
        print("the run printed no hardware decode summary", file=sys.stderr)
        return 1
    if summary["decoder"] != f"videotoolbox.{codec}":
        print(f"unexpected decoder {summary['decoder']}", file=sys.stderr)
        return 1
    if int(summary["mapped"]) == 0 or int(summary["imported"]) != 0:
        print("a headless run takes the mapped path only", file=sys.stderr)
        return 1
    if int(summary["cpu"]) != 0 or int(summary["refused"]) != 0:
        print("a hardware run presented other frames", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
