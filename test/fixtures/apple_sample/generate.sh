#!/usr/bin/env bash
set -euo pipefail

output="${1:?usage: generate.sh <output directory>}"
mkdir -p "${output}"
duration=30

video() {
  ffmpeg -loglevel error -y -f lavfi -i "testsrc=size=160x90:rate=25:duration=${duration}" \
    -c:v libx264 -preset veryslow -b:v 40k -g 50 -keyint_min 50 -sc_threshold 0 -bf 2 -pix_fmt yuv420p \
    -f hls -hls_time 2 -hls_playlist_type vod -hls_segment_type fmp4 \
    -hls_flags single_file \
    -hls_fmp4_init_filename video.m4s -hls_segment_filename "${output}/video.m4s" \
    "${output}/video.m3u8"
}

audio() {
  local name="$1" frequency="$2"
  ffmpeg -loglevel error -y -f lavfi -i "sine=frequency=${frequency}:duration=${duration}:sample_rate=48000" \
    -c:a aac -b:a 24k \
    -f hls -hls_time 2 -hls_playlist_type vod -hls_segment_type fmp4 \
    -hls_flags single_file \
    -hls_segment_filename "${output}/${name}.m4s" \
    "${output}/${name}.m3u8"
}

subtitles() {
  {
    printf 'WEBVTT\n\n'
    for second in $(seq 0 2 $((duration - 2))); do
      printf '00:00:%02d.000 --> 00:00:%02d.900\nCaption at second %d\n\n' "${second}" "$((second + 1))" "${second}"
    done
  } > "${output}/captions.vtt"
  cat > "${output}/captions.m3u8" <<PLAYLIST
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:${duration}
#EXT-X-PLAYLIST-TYPE:VOD
#EXTINF:${duration}.000,
captions.vtt
#EXT-X-ENDLIST
PLAYLIST
}

video
audio english 440
audio spanish 660
subtitles
cat > "${output}/master.m3u8" <<'PLAYLIST'
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="English",LANGUAGE="en",DEFAULT=YES,AUTOSELECT=YES,URI="english.m3u8"
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="Espanol",LANGUAGE="es",DEFAULT=NO,AUTOSELECT=YES,URI="spanish.m3u8"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="text",NAME="English",LANGUAGE="en",DEFAULT=NO,AUTOSELECT=YES,URI="captions.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=120000,RESOLUTION=160x90,CODECS="avc1.64000b,mp4a.40.2",AUDIO="audio",SUBTITLES="text"
video.m3u8
PLAYLIST
