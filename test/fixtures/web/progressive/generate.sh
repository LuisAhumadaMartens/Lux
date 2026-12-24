#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  echo "usage: $0 OUTPUT_DIR" >&2
  exit 2
fi

out="$1"
ffmpeg_bin="${FFMPEG:-ffmpeg}"
mkdir -p "${out}"

stream=3
width=192
height=128
frames=50
rate=25
seconds=2

word="(2147483648+${stream}*16777216+N)"
cell="(floor(16*Y/H)*8+floor(16*X/W))"
bit="if(lt(${cell},32),mod(floor(${word}/pow(2,31-${cell})),2),1-mod(floor(${word}/pow(2,63-${cell})),2))"
inside="lt(X,W/2)*lt(Y,H/2)"
filter="geq=lum='if(${inside},16+219*(${bit}),lum(X,Y))':cb='if(${inside},128,cb(X,Y))':cr='if(${inside},128,cr(X,Y))'"
source="testsrc2=size=${width}x${height}:rate=${rate}:duration=${seconds},format=yuv420p,${filter}"
tone="sine=frequency=440:sample_rate=48000:duration=${seconds}"
bitexact=(-fflags +bitexact -flags:v +bitexact -flags:a +bitexact -map_metadata -1)

encode() {
  local name="$1"
  shift
  "${ffmpeg_bin}" -nostdin -hide_banner -loglevel error -y -f lavfi -i "${source}" -f lavfi -i "${tone}" \
    -map 0:v -map 1:a -frames:v "${frames}" -ac 2 -pix_fmt yuv420p "$@" "${bitexact[@]}" "${out}/${name}"
}

vp9=(-c:v libvpx-vp9 -threads 1 -row-mt 0 -b:v 0 -crf 18 -g 25 -keyint_min 25 -auto-alt-ref 0
  -lag-in-frames 0 -deadline good -cpu-used 4)
av1=(-c:v libsvtav1 -preset 8 -crf 18 -g 25 -svtav1-params "scd=0:keyint=25")
h264=(-c:v libx264 -threads 1 -profile:v high -preset medium -crf 18 -g 25 -keyint_min 25 -bf 2
  -x264-params "scenecut=0:open-gop=0")

encode stamped_vp9_opus.webm "${vp9[@]}" -c:a libopus -b:a 64k
encode stamped_av1_opus.webm "${av1[@]}" -c:a libopus -b:a 64k
encode stamped_vp9_opus.mkv "${vp9[@]}" -c:a libopus -b:a 64k
encode stamped_h264_aac.mkv "${h264[@]}" -c:a aac -b:a 64k
