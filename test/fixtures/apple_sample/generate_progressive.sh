#!/usr/bin/env bash
set -euo pipefail

output="${1:?usage: generate_progressive.sh <output directory>}"
mkdir -p "$output"

"${FFMPEG:-ffmpeg}" -nostdin -loglevel error -y \
  -f lavfi -i 'testsrc=size=1280x534:rate=24:duration=10' \
  -f lavfi -i 'aevalsrc=0.1*sin(2*PI*440*t)|0.1*sin(2*PI*660*t):s=44100:d=10' \
  -c:v libx264 -profile:v main -level:v 3.1 -pix_fmt yuv420p -crf 28 -g 48 -threads:v 1 \
  -c:a libmp3lame -b:a 96k -metadata:s:a:0 language=eng \
  -fflags +bitexact -flags:v +bitexact -flags:a +bitexact \
  -movflags +faststart "$output/progressive-h264-mp3.mov"
