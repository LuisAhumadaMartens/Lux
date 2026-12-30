#!/usr/bin/env bash
set -euo pipefail
out="${1:?usage: generate.sh OUTPUT_DIRECTORY}"
ffmpeg_bin="${FFMPEG:-ffmpeg}"
mkdir -p "$out"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
pattern="color=red:s=160x90:r=5:d=4,drawbox=80:0:80:45:lime:t=fill,drawbox=0:45:80:45:blue:t=fill,drawbox=80:45:80:45:yellow:t=fill"
"$ffmpeg_bin" -nostdin -hide_banner -loglevel error -y -f lavfi -i "$pattern" \
  -c:v libvpx-vp9 -threads 1 -pix_fmt yuv420p -crf 18 -b:v 0 -fflags +bitexact -flags:v +bitexact "$scratch/colours.mp4"
"$ffmpeg_bin" -nostdin -hide_banner -loglevel error -y -f lavfi -i "$pattern" \
  -c:v libx264 -threads 1 -pix_fmt yuv420p -profile:v baseline -level:v 1.0 -crf 18 -fflags +bitexact -flags:v +bitexact "$scratch/colours-avc.mp4"
for suffix in "" "-avc"; do
  for angle in 90 180 270; do
    "$ffmpeg_bin" -nostdin -hide_banner -loglevel error -y -display_rotation "-$angle" -i "$scratch/colours$suffix.mp4" \
      -map 0:v -c copy -fflags +bitexact -movflags +faststart "$out/clockwise-$angle$suffix.mp4"
  done
done
