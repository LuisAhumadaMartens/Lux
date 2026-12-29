import argparse
import pathlib
import re

import generate_clip


DURATION_SECONDS = 60
CLIP_OPTIONS = (
    "--fps", "50", "--sample-rate", "48000", "--duration", str(DURATION_SECONDS),
    "--marker-hz", "10",
)


def rendition(playlist):
    text = playlist.read_text(encoding="utf-8")
    segments = re.findall(r"^#EXTINF:([^,]+),\n([^#\n]+)$", text, re.MULTILINE)
    if len(segments) != DURATION_SECONDS // 2 or any(
            abs(float(duration) - 2) > 0.001 for duration, _ in segments):
        raise ValueError(f"{playlist} must contain thirty two-second segments")
    init_map = re.search(r'^#EXT-X-MAP:URI="([^"]+)"$', text, re.MULTILINE)
    if init_map is None:
        raise ValueError(f"{playlist} has no initialisation segment")
    prefix = playlist.parent.name
    return (
        f'#EXT-X-MAP:URI="{prefix}/{init_map[1]}"',
        [f"#EXTINF:{duration},\n{prefix}/{segment}" for duration, segment in segments],
    )


def generate(output, ffmpeg):
    for name, segment_type, width in (
        ("high", "fmp4", "640"), ("low", "fmp4", "320"), ("ts", "mpegts", "640"),
    ):
        result = generate_clip.main([
            str(output / name / "index.m3u8"), "--container", "hls",
            "--hls-segment-type", segment_type, "--width", width, "--ffmpeg", ffmpeg,
            *CLIP_OPTIONS,
        ])
        if result:
            return result
    high_map, high_segments = rendition(output / "high" / "index.m3u8")
    low_map, low_segments = rendition(output / "low" / "index.m3u8")
    header = [
        "#EXTM3U", "#EXT-X-VERSION:7", "#EXT-X-TARGETDURATION:2",
        "#EXT-X-MEDIA-SEQUENCE:0", "#EXT-X-PLAYLIST-TYPE:VOD",
        "#EXT-X-INDEPENDENT-SEGMENTS",
    ]
    split = len(high_segments) // 2
    for name, body in (
        ("index.m3u8", [high_map, *high_segments]),
        ("switch.m3u8", [low_map, *low_segments[:split], "#EXT-X-DISCONTINUITY",
                         high_map, *high_segments[split:]]),
    ):
        (output / name).write_text(
            "\n".join([*header, *body, "#EXT-X-ENDLIST", ""]), encoding="utf-8")
    return 0


def main():
    parser = argparse.ArgumentParser(description="Generate the demo A/V marker playlists")
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    return generate(args.output, args.ffmpeg)


if __name__ == "__main__":
    raise SystemExit(main())
