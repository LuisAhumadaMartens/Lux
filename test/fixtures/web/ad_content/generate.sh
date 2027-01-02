#!/usr/bin/env bash
set -euo pipefail

output="${1:?usage: generate.sh <output directory>}"
mkdir -p "${output}"

clip() {
  ffmpeg -loglevel error -y \
    -f lavfi -i "testsrc2=size=160x90:rate=10:duration=20" \
    -f lavfi -i "sine=frequency=440:duration=20:sample_rate=48000" \
    "${@:1:$#-1}" -g 10 -keyint_min 10 -sc_threshold 0 -pix_fmt yuv420p -shortest -map_metadata -1 -movflags +faststart "${@: -1}"
}

clip -c:v libvpx-vp9 -b:v 40k -deadline good -cpu-used 4 -c:a libopus -b:a 16k "${output}/vp9_opus_20s.mp4"
clip -c:v libx264 -profile:v baseline -b:v 40k -c:a aac -b:a 24k "${output}/h264_aac_20s.mp4"
