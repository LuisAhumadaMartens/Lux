#!/usr/bin/env bash
set -euo pipefail

output="${1:?usage: generate.sh <output directory>}"
mkdir -p "${output}"

"${FFMPEG:-ffmpeg}" -nostdin -loglevel error -y \
  -f lavfi -i 'testsrc=size=160x90:rate=25:duration=12' \
  -f lavfi -i 'testsrc=size=320x180:rate=25:duration=12' \
  -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=12' \
  -map 0:v -map 1:v -map 2:a -c:v libx264 -profile:v main -pix_fmt yuv420p -threads:v 1 -preset fast \
  -level:v:0 1.1 -level:v:1 3.0 -b:v:0 40k -b:v:1 90k -g 50 -keyint_min 50 -sc_threshold 0 -bf 0 \
  -c:a aac -b:a 32k -ac 2 -fflags +bitexact -flags:v +bitexact -flags:a +bitexact -map_metadata -1 \
  -f dash -seg_duration 2 -adaptation_sets 'id=0,streams=v id=1,streams=a' \
  -init_seg_name 'init_$RepresentationID$.mp4' -media_seg_name 'media_$RepresentationID$_$Number$.m4s' \
  "${output}/manifest.mpd"
