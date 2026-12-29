#!/usr/bin/env bash
set -euo pipefail

output="${1:?usage: generate.sh <output directory>}"
mkdir -p "$output"
input=$(mktemp)
trap 'rm -f "$input"' EXIT
ffmpeg=("${FFMPEG:-ffmpeg}" -nostdin -loglevel error -y)

"${ffmpeg[@]}" -f lavfi -i 'testsrc=size=160x90:rate=25:duration=2' \
  -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=2' \
  -map 0:v -map 1:a -c:v libx264 -profile:v main -pix_fmt yuv420p -threads:v 1 \
  -g 25 -bf 2 -x264-params scenecut=0:b-adapt=0 -c:a aac -b:a 48k -ac 2 \
  -fflags +bitexact -flags:v +bitexact -flags:a +bitexact -map_metadata -1 -f mp4 "$input"

remux=(-i "$input" -map 0:v -map 0:a -c copy -fflags +bitexact)
hls=(-f hls -hls_time 1 -hls_playlist_type vod -hls_flags independent_segments)
"${ffmpeg[@]}" "${remux[@]}" "${hls[@]}" -hls_segment_filename "$output/hls-ts-%d.ts" \
  "$output/hls-ts.m3u8"
"${ffmpeg[@]}" "${remux[@]}" "${hls[@]}" -hls_segment_type fmp4 \
  -hls_fmp4_init_filename hls-fmp4-init.mp4 -hls_segment_filename "$output/hls-fmp4-%d.m4s" \
  "$output/hls-fmp4.m3u8"
"${ffmpeg[@]}" "${remux[@]}" -f dash -seg_duration 1 -adaptation_sets 'id=0,streams=v id=1,streams=a' \
  -init_seg_name "dash-init-\$RepresentationID\$.mp4" -media_seg_name "dash-\$RepresentationID\$-\$Number\$.m4s" \
  "$output/dash.mpd"
"${ffmpeg[@]}" "${remux[@]}" -f matroska "$output/matroska.mkv"
"${ffmpeg[@]}" -i "$input" -map 0:a -c copy -fflags +bitexact -f adts "$output/audio.aac"
tone=(-f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=2' -ac 2 -fflags +bitexact -flags:a +bitexact
  -map_metadata -1)
"${ffmpeg[@]}" "${tone[@]}" -c:a libmp3lame -b:a 64k -id3v2_version 0 -write_xing 0 -f mp3 "$output/audio.mp3"
"${ffmpeg[@]}" "${tone[@]}" -c:a ac3 -b:a 96k -f ac3 "$output/audio.ac3"
"${ffmpeg[@]}" "${tone[@]}" -c:a eac3 -b:a 96k -f eac3 "$output/audio.eac3"
"${ffmpeg[@]}" -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=10' -ac 2 -fflags +bitexact \
  -flags:a +bitexact -map_metadata -1 -c:a libopus -b:a 64k -f webm "$output/audio-opus.webm"
"${ffmpeg[@]}" -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=4' -ac 2 -fflags +bitexact \
  -flags:a +bitexact -map_metadata -1 -c:a aac -b:a 48k -movflags +faststart -f mp4 "$output/audio-aac.mp4"

"${ffmpeg[@]}" -i "$input" -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=2' \
  -f lavfi -i 'sine=frequency=880:sample_rate=48000:duration=2' \
  -map 0:v -map 1:a -map 2:a -c:v copy -c:a:0 pcm_s16le -c:a:1 alac \
  -fflags +bitexact -flags:a +bitexact -map_metadata -1 -movflags +faststart -f mov "$output/lossless-audio.mov"
