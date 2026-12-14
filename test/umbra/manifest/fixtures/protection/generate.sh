#!/usr/bin/env bash
set -euo pipefail

out="$(cd "$(dirname "$0")" && pwd)"
ffmpeg="${FFMPEG:-ffmpeg}"
packager="${PACKAGER:-packager}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

"$ffmpeg" -hide_banner -loglevel error -nostdin \
  -f lavfi -i "testsrc=size=160x90:rate=25:duration=4,format=yuv420p" \
  -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" \
  -c:v libx264 -preset veryfast -threads 1 -g 25 -bf 0 -c:a aac -b:a 64k \
  -fflags +bitexact -flags:v +bitexact -flags:a +bitexact "$work/clear.mp4"

key=(--enable_raw_key_encryption
  --keys label=:key_id=a7e61c373e219033c21091fa607bf3b8:key=76a6c65c5ea762046bd749a2e632ccbb
  --iv 00112233445566778899aabbccddeeff
  --clear_lead 0 --segment_duration 2 --generate_static_live_mpd
  --create_session_keys)

package() {
  local scheme="$1" systems="$2"
  shift 2
  mkdir -p "$work/$scheme"
  (cd "$work/$scheme" && "$packager" --quiet \
    "in=$work/clear.mp4,stream=video,init_segment=v/init.mp4,segment_template=v/\$Number\$.m4s,playlist_name=video.m3u8" \
    "in=$work/clear.mp4,stream=audio,init_segment=a/init.mp4,segment_template=a/\$Number\$.m4s,playlist_name=audio.m3u8,hls_group_id=audio,hls_name=English,language=en" \
    "${key[@]}" --protection_scheme "$scheme" --protection_systems "$systems" "$@" \
    --mpd_output dash.mpd --hls_master_playlist_output master.m3u8)
  sed '/^<!--Generated with/d' "$work/$scheme/dash.mpd" > "$out/shaka_$scheme.mpd"
  for playlist in master video; do
    sed '/^## Generated with/d' "$work/$scheme/$playlist.m3u8" \
      > "$out/shaka_${scheme}_$playlist.m3u8"
  done
}

package cenc Widevine,PlayReady,CommonSystem
package cbcs Widevine,PlayReady,FairPlay \
  --hls_key_uri skd://a7e61c373e219033c21091fa607bf3b8
