#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  exit 2
fi

output="$1"
directory="$(dirname "$output")"
name="$(basename "$output" .m3u8)"
segment="$directory/$name-%03d.ts"
input="testsrc=size=320x180:rate=24:duration=8,format=yuv420p"
audio="sine=frequency=440:sample_rate=48000:duration=8"
mode="$name"
flags=()
extra=()

if [ "$mode" = "hls-live-simulator" ]; then
  extra=(-hls_list_size 3 -hls_flags delete_segments)
elif [ "$mode" = "hls-byte-range" ]; then
  extra=(-hls_flags single_file)
  segment="$directory/$name.ts"
elif [ "$mode" = "hls-aes128" ]; then
  printf '0123456789abcdef' > "$directory/key.bin"
  printf 'key.bin\n%s\n' "$directory/key.bin" > "$directory/key-info"
  extra=(-hls_key_info_file "$directory/key-info")
elif [ "$mode" = "hls-packed-audio" ]; then
  "${FFMPEG:-ffmpeg}" -nostdin -hide_banner -loglevel error -y \
    -f lavfi -i "$audio" -vn -c:a aac -b:a 96k -f adts "$directory/$name.aac"
  printf '#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:8\n#EXTINF:8,\n%s.aac\n#EXT-X-ENDLIST\n' "$name" > "$output"
  exit 0
fi

if [ "$mode" = "hls-aes128-frame-comparison" ]; then
  first_sequence=254
  rotation_sequence=256
  explicit_iv=9876543210abcdef0123456789fedcba
  packet=188
  "${FFMPEG:-ffmpeg}" -nostdin -hide_banner -loglevel error -y \
    -f lavfi -i "testsrc=size=320x180:rate=24:duration=4,format=yuv420p" \
    -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" \
    -map 0:v -map 1:a -c:v libx264 -profile:v baseline -level:v 3.0 \
    -threads 1 -g 24 -bf 0 -c:a aac -b:a 96k -hls_time 1 -hls_list_size 0 \
    -start_number "$first_sequence" -hls_segment_filename "$segment" "$output"
  sequence=$first_sequence
  while IFS= read -r line; do
    if [[ "$line" != "$name"-*.ts ]]; then
      continue
    fi
    clear="$directory/$line"
    layout=
    for index in 0 1 2 3; do
      layout+="$(od -An -v -tx1 -j "$((index * packet))" -N 3 "$clear" | tr -d ' \n')"
    done
    if [ "$layout" != 474011474000475000474100 ]; then
      printf '%s does not start with SDT, PAT, PMT and a video packet\n' "$line" >&2
      exit 1
    fi
    if [ "$sequence" -eq "$first_sequence" ]; then
      tail -c "+$((packet + 1))" "$clear" > "$clear.tmp"
    else
      {
        head -c "$((4 * packet))" "$clear" | tail -c "$packet"
        head -c "$((3 * packet))" "$clear" | tail -c "$((2 * packet))"
        tail -c "+$((4 * packet + 1))" "$clear"
      } > "$clear.tmp"
    fi
    mv "$clear.tmp" "$clear"
    sequence=$((sequence + 1))
  done < "$output"
  printf '0123456789abcdef' > "$directory/$name-key-a.bin"
  printf 'fedcba9876543210' > "$directory/$name-key-b.bin"
  for variant in explicit-iv sequence-iv key-rotation; do
    sequence=$first_sequence
    key=a
    iv=
    while IFS= read -r line; do
      if [[ "$line" == '#EXTINF:'* ]]; then
        if [ "$sequence" -eq "$first_sequence" ]; then
          if [ "$variant" != sequence-iv ]; then
            iv=$explicit_iv
          fi
          printf '#EXT-X-KEY:METHOD=AES-128,URI="%s-key-a.bin"%s\n' "$name" "${iv:+,IV=0x$iv}"
        elif [ "$variant" = key-rotation ] && [ "$sequence" -eq "$rotation_sequence" ]; then
          key=b
          iv=
          printf '#EXT-X-KEY:METHOD=AES-128,URI="%s-key-b.bin"\n' "$name"
        fi
      elif [[ "$line" == "$name"-*.ts ]]; then
        encrypted="$name-$variant-${line#"$name"-}"
        openssl enc -aes-128-cbc \
          -K "$(od -An -v -tx1 "$directory/$name-key-$key.bin" | tr -d ' \n')" \
          -iv "${iv:-$(printf '%032x' "$sequence")}" \
          -in "$directory/$line" -out "$directory/$encrypted"
        line=$encrypted
        sequence=$((sequence + 1))
      fi
      printf '%s\n' "$line"
    done < "$output" > "$directory/$name-$variant.m3u8"
  done
  sed "s/,IV=0x$explicit_iv//" "$directory/$name-explicit-iv.m3u8" \
    > "$directory/$name-ignored-explicit-iv.m3u8"
  sed "s/-key-a.bin\"/&,IV=0x$(printf '%032x' "$first_sequence")/" \
    "$directory/$name-sequence-iv.m3u8" > "$directory/$name-reused-sequence-iv.m3u8"
  sed "s/-key-b.bin\"/&,IV=0x$explicit_iv/" "$directory/$name-key-rotation.m3u8" \
    > "$directory/$name-kept-explicit-iv.m3u8"
  grep -v -e '-key-b.bin"' "$directory/$name-key-rotation.m3u8" \
    > "$directory/$name-ignored-key-rotation.m3u8"
  exit 0
fi

if [ "$mode" = "hls-timestamp-rebase" ]; then
  part_input="testsrc=size=320x180:rate=24:duration=4,format=yuv420p"
  part_audio="sine=frequency=440:sample_rate=48000:duration=4"
  for part in a b; do
    offset=0
    if [ "$part" = "b" ]; then
      offset=3600
    fi
    "${FFMPEG:-ffmpeg}" -nostdin -hide_banner -loglevel error -y \
      -f lavfi -i "$part_input" -f lavfi -i "$part_audio" \
      -map 0:v -map 1:a -c:v libx264 -profile:v baseline -level:v 3.0 \
      -threads 1 -g 48 -bf 0 -c:a aac -b:a 96k -output_ts_offset "$offset" \
      -hls_time 2 -hls_list_size 0 \
      -hls_segment_filename "$directory/$name-$part-%03d.ts" \
      "$directory/$name-$part.m3u8"
  done
  {
    grep -v '^#EXT-X-ENDLIST' "$directory/$name-a.m3u8"
    printf '#EXT-X-DISCONTINUITY\n'
    grep -v -e '^#EXTM3U' -e '^#EXT-X-VERSION' -e '^#EXT-X-TARGETDURATION' \
      -e '^#EXT-X-MEDIA-SEQUENCE' -e '^#EXT-X-PLAYLIST-TYPE' \
      "$directory/$name-b.m3u8"
  } > "$output"
  exit 0
fi

"${FFMPEG:-ffmpeg}" -nostdin -hide_banner -loglevel error -y \
  -f lavfi -i "$input" -f lavfi -i "$audio" \
  -map 0:v -map 1:a -c:v libx264 -profile:v baseline -level:v 3.0 \
  -threads 1 -g 48 -bf 0 -c:a aac -b:a 96k -hls_time 2 \
  -hls_list_size 0 -hls_segment_filename "$segment" "${extra[@]}" "$output"

if [ "$mode" = "hls-discontinuities" ]; then
  awk 'BEGIN { count = 0 } /^#EXTINF:/ { count++; if (count == 2) print "#EXT-X-DISCONTINUITY" } { print }' "$output" > "$output.tmp"
  mv "$output.tmp" "$output"
elif [ "$mode" = "hls-gaps" ]; then
  awk 'BEGIN { inserted = 0 } /^#EXTINF:/ && !inserted { print "#EXT-X-GAP"; inserted = 1 } { print }' "$output" > "$output.tmp"
  mv "$output.tmp" "$output"
fi
