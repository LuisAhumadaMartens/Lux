#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
  exit 2
fi

output="$1"
sample_rate=48000
duration=656
samples_without_aac_priming=$((sample_rate * duration - 1024))

"${FFMPEG:-ffmpeg}" -nostdin -hide_banner -loglevel error -y \
  -f lavfi -i "sine=frequency=997:sample_rate=$sample_rate:duration=$duration" \
  -map 0:a -ac 2 -c:a aac -b:a 64k \
  -af "atrim=end_sample=$samples_without_aac_priming" -bsf:a setts=ts=TS-STARTPTS \
  -fflags +bitexact -flags:a +bitexact -map_metadata -1 \
  -f dash -seg_duration 2 -use_template 0 -use_timeline 0 \
  -single_file 1 -global_sidx 1 "$output"

python3 - "$output" <<'PY'
import pathlib
import struct
import sys
import xml.etree.ElementTree as ET

namespace = "urn:mpeg:dash:schema:mpd:2011"
ET.register_namespace("", namespace)
ET.register_namespace("xsi", "http://www.w3.org/2001/XMLSchema-instance")


def tag(name):
    return f"{{{namespace}}}{name}"


def index_range(media):
    offset = 0
    while offset + 8 <= len(media):
        size, kind = struct.unpack_from(">I4s", media, offset)
        if size < 8 or offset + size > len(media):
            break
        if kind == b"sidx":
            return offset, offset + size - 1
        offset += size
    raise ValueError("FFmpeg did not write a global SIDX box")


path = pathlib.Path(sys.argv[1])
document = ET.parse(path)
root = document.getroot()
root.set("profiles", "urn:mpeg:dash:profile:isoff-on-demand:2011")
for representation in root.iter(tag("Representation")):
    media = path.with_name(representation.findtext(tag("BaseURL")))
    start, end = index_range(media.read_bytes())
    representation.remove(representation.find(tag("SegmentList")))
    base = ET.SubElement(representation, tag("SegmentBase"),
                         indexRange=f"{start}-{end}", indexRangeExact="true")
    ET.SubElement(base, tag("Initialization"), range=f"0-{start - 1}")
ET.indent(document)
document.write(path, encoding="utf-8", xml_declaration=True)
PY
