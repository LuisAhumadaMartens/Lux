#!/usr/bin/env python3
import argparse
import pathlib
import subprocess
import sys


RATES = {
    "23.976": ("24000/1001", 24),
    "25": ("25/1", 25),
    "29.97": ("30000/1001", 30),
    "50": ("50/1", 50),
    "59.94": ("60000/1001", 60),
}
CONTAINERS = {
    "hls": ("libx264", "aac", "hls"),
    "mp4": ("libx264", "aac", "mp4"),
    "ts": ("libx264", "aac", "mpegts"),
    "webm": ("libvpx-vp9", "libvorbis", "webm"),
}


def command(args):
    rate, event_frames = RATES[args.fps]
    width = args.width
    height = width * 9 // 16
    video_codec, audio_codec, muxer = CONTAINERS[args.container]
    if args.vorbis_encoder is not None:
        audio_codec = args.vorbis_encoder
    video_options = (
        ["-preset", "ultrafast"] if video_codec == "libx264"
        else ["-deadline", "realtime", "-cpu-used", "8"]
    )
    frame_period = event_frames / (float(rate.split("/")[0]) / float(rate.split("/")[1]))
    if args.marker_hz is None:
        audio_phase = f"mod(t\\,{frame_period:.12g})"
        beep_length = args.beep_ms / 1000
        patch = "x=0:y=0:w=iw:h=ih"
        backing = ""
        flash_frames = 1
        keyframe_interval = event_frames
    else:
        keyframe_interval = event_frames * 2
        event_frames //= args.marker_hz
        audio_phase = f"mod(n\\,{args.sample_rate // args.marker_hz})"
        beep_length = args.beep_ms * args.sample_rate // 1000
        patch = "x=iw*0.45:y=ih*0.45:w=iw*0.1:h=ih*0.1"
        backing = f"drawbox={patch}:color=black:t=fill,"
        flash_frames = min(2, event_frames - 1)
    audio_marker = f"lt({audio_phase}\\,{beep_length:.12g})"
    video_marker = f"lt(mod(n,{event_frames}),{flash_frames})"
    if args.marker_lead_in:
        audio_marker = f"gte(t\\,{args.marker_lead_in})*{audio_marker}"
        video_marker = f"gte(t,{args.marker_lead_in})*{video_marker}"
    beep = f"if({audio_marker}\\,0.5*sin(2*PI*1000*t)\\,0)"
    video = (
        f"testsrc=size={width}x{height}:rate={rate}:duration={args.duration},"
        f"format=yuv420p,{backing}drawbox={patch}:color=white:t=fill:"
        f"enable='{video_marker}'"
    )
    right = "0.1*sin(2*PI*1000*t)" if args.continuity_tone else beep
    audio = (
        f"aevalsrc=exprs='{beep}|{right}':sample_rate={args.sample_rate}:"
        f"duration={args.duration}:channel_layout=stereo"
    )
    result = [
        args.ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error", "-y",
        "-f", "lavfi", "-i", video,
        "-f", "lavfi", "-i", audio,
        "-map", "0:v", "-map", "1:a", "-t", str(args.duration),
        "-c:v", video_codec, *video_options,
        "-threads", "1", "-g", str(keyframe_interval), "-bf", "0",
        "-c:a", audio_codec, "-ar", str(args.sample_rate), "-b:a", "128k",
        "-map_metadata", "-1", "-f", muxer, str(args.output),
    ]
    if audio_codec == "vorbis":
        result[-1:-1] = ["-strict", "experimental"]
    if args.container == "mp4":
        result[-1:-1] = ["-movflags", "+faststart"]
    if args.container == "ts":
        result[-1:-1] = ["-muxdelay", "0", "-muxpreload", "0"]
    if args.container == "hls":
        x264_params = "scenecut=0:open-gop=0"
        if args.hls_segment_type == "fmp4":
            x264_params += ":repeat-headers=1"
            result[-3:-3] = ["-tag:v", "avc3"]
        result[-3:-3] = [
            "-x264-params", x264_params,
            "-hls_time", "2", "-hls_segment_type", args.hls_segment_type,
            "-hls_playlist_type", "vod", "-hls_flags", "independent_segments",
        ]
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description="Generate a flash/beep synchronisation clip")
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--container", choices=CONTAINERS, required=True)
    parser.add_argument("--fps", choices=RATES, required=True)
    parser.add_argument("--sample-rate", choices=(44100, 48000), type=int, required=True)
    parser.add_argument("--duration", type=int, default=600)
    parser.add_argument("--beep-ms", type=int, default=10)
    parser.add_argument("--marker-hz", type=int)
    parser.add_argument("--continuity-tone", action="store_true",
                        help="Replace the right-channel beep with a continuous 1 kHz tone")
    parser.add_argument("--marker-lead-in", type=int, default=0,
                        help="Suppress markers for this many seconds at the start")
    parser.add_argument("--width", type=int, choices=(320, 640), default=640)
    parser.add_argument("--hls-segment-type", choices=("mpegts", "fmp4"), default="mpegts")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--vorbis-encoder", choices=("libvorbis", "vorbis"))
    args = parser.parse_args(argv)
    if args.duration < 1:
        parser.error("duration must be positive")
    if not 0 <= args.marker_lead_in < args.duration:
        parser.error("marker lead-in must be non-negative and shorter than the clip")
    if not 1 <= args.beep_ms <= 500:
        parser.error("beep length must be between 1 and 500 ms")
    if args.marker_hz is not None:
        rate, frames = RATES[args.fps]
        numerator, denominator = map(int, rate.split("/"))
        if (args.marker_hz < 1 or numerator != frames * denominator
                or frames % args.marker_hz or frames // args.marker_hz < 2
                or args.sample_rate % args.marker_hz
                or args.beep_ms * args.marker_hz >= 1000):
            parser.error("marker frequency must divide both integral rates and leave a gap after each beep")
    if args.hls_segment_type == "fmp4" and args.container != "hls":
        parser.error("--hls-segment-type fmp4 requires --container hls")
    if args.vorbis_encoder is not None and args.container != "webm":
        parser.error("--vorbis-encoder requires --container webm")
    if args.container == "hls" and args.output.suffix != ".m3u8":
        parser.error("HLS output requires a .m3u8 playlist path")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    invocation = command(args)
    try:
        result = subprocess.run(invocation, check=False)
    except FileNotFoundError:
        print(f"{args.ffmpeg} is required to generate clips", file=sys.stderr)
        return 127
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
