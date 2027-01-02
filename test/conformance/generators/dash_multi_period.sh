#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  exit 2
fi

output="$1"
sample_rate=64000
frame_rate=10
first_duration=250
second_duration=344

encode_period() {
  local id="$1" duration="$2" frequency="$3"
  local samples_without_aac_priming=$((sample_rate * duration - 1024))

  "${FFMPEG:-ffmpeg}" -nostdin -hide_banner -loglevel error -y \
    -f lavfi -i "testsrc=size=160x90:rate=$frame_rate:duration=$duration,format=yuv420p" \
    -f lavfi -i "sine=frequency=$frequency:sample_rate=$sample_rate:duration=$duration" \
    -map 0:v -map 1:a -c:v libx264 -threads 1 -profile:v main -level:v 3.1 \
    -g "$((frame_rate * 2))" -bf 0 -x264-params cabac=1:scenecut=0 \
    -c:a aac -ac 2 -b:a 64k -af "atrim=end_sample=$samples_without_aac_priming" \
    -bsf:a setts=ts=TS-STARTPTS -fflags +bitexact -flags:v +bitexact -map_metadata -1 \
    -f dash -seg_duration 2 -use_template 1 -use_timeline 0 \
    -init_seg_name "$id-init-\$RepresentationID\$.m4s" \
    -media_seg_name "$id-\$RepresentationID\$-\$Number\$.m4s" \
    "$output.$id.mpd"
}

encode_period first "$first_duration" 440
encode_period second "$second_duration" 660

python3 - "$output" "$first_duration" "$second_duration" <<'PY'
import pathlib
import sys
import xml.etree.ElementTree as ET

namespace = "urn:mpeg:dash:schema:mpd:2011"
ET.register_namespace("", namespace)
ET.register_namespace("xsi", "http://www.w3.org/2001/XMLSchema-instance")

output = pathlib.Path(sys.argv[1])
first_duration, second_duration = map(int, sys.argv[2:])
first_path = output.with_name(output.name + ".first.mpd")
second_path = output.with_name(output.name + ".second.mpd")
document = ET.parse(first_path)
root = document.getroot()
root.set("mediaPresentationDuration", f"PT{first_duration + second_duration}S")
first = root.find(f"{{{namespace}}}Period")
second = ET.parse(second_path).getroot().find(f"{{{namespace}}}Period")
for period, identifier, start, duration in (
    (first, "first", 0, first_duration),
    (second, "second", first_duration, second_duration),
):
    period.set("id", identifier)
    period.set("start", f"PT{start}S")
    period.set("duration", f"PT{duration}S")
root.append(second)
ET.indent(document)
document.write(output, encoding="utf-8", xml_declaration=True)
first_path.unlink()
second_path.unlink()
PY
