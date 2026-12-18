#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  echo "usage: $0 OUTPUT_DIR" >&2
  exit 2
fi

out="$1"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../.." && pwd)"
mkdir -p "${out}"

python3 "${root}/tools/av_sync/generate_clip.py" "${out}/flash_beep_vp9_vorbis.webm" \
  --container webm --fps 25 --sample-rate 48000 --duration 12 --ffmpeg "${FFMPEG:-ffmpeg}"
