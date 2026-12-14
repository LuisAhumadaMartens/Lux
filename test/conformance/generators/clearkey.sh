#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  echo "usage: $0 OUTPUT.mp4" >&2
  exit 2
fi

"${FFMPEG:-ffmpeg}" -nostdin -hide_banner -loglevel error -y \
  -f lavfi -i "testsrc=size=320x180:rate=30:duration=4" \
  -f lavfi -i "sine=frequency=1000:sample_rate=48000:duration=4" \
  -map 0:v -map 1:a \
  -c:v libx264 -profile:v baseline -level 3.0 -pix_fmt yuv420p -g 30 -bf 0 \
  -c:a aac -b:a 64k -ac 1 \
  -encryption_scheme cenc-aes-ctr \
  -encryption_kid 1f2e3d4c5b6a79881f2e3d4c5b6a7988 \
  -encryption_key 3b8cd2fa1e7c4d0a9f6b5e2c8a1d7f40 \
  -fflags +bitexact -flags:v +bitexact -flags:a +bitexact -map_metadata -1 -movflags +faststart \
  "$1"
