#!/usr/bin/env python3
import argparse
import pathlib
import struct

CONTAINERS = [b"moov", b"trak", b"mdia", b"minf", b"stbl"]
MASTERING_DISPLAY = (13250, 34500, 7500, 3000, 34000, 16000, 15635, 16450)
LUMINANCE = (10000000, 1)


def boxes(data, start, end):
    position = start
    while position + 8 <= end:
        size, kind = struct.unpack_from(">I4s", data, position)
        if size < 8 or position + size > end:
            raise ValueError(f"bad box at {position}")
        yield position, size, kind
        position += size


def find(data, start, end, kind):
    for position, size, found in boxes(data, start, end):
        if found == kind:
            return position, size
    raise ValueError(f"missing {kind!r}")


def box(kind, payload):
    return struct.pack(">I4s", 8 + len(payload), kind) + payload


def mdcv():
    return box(b"mdcv", struct.pack(">8H2I", *MASTERING_DISPLAY, *LUMINANCE))


def clli(values):
    max_cll, max_fall = (int(value) for value in values.split(","))
    return box(b"clli", struct.pack(">2H", max_cll, max_fall))


def colr(values):
    primaries, transfer, matrix, full_range = (
        int(value) for value in values.split(","))
    return box(b"colr", b"nclx" + struct.pack(
        ">3HB", primaries, transfer, matrix, 0x80 if full_range else 0))


def dolby_vision(values):
    profile, level, compatibility = (int(value) for value in values.split(","))
    kind = b"dvvC" if profile > 7 else b"dvcC"
    payload = bytes([
        1,
        0,
        (profile << 1) | (level >> 5),
        ((level & 0x1F) << 3) | 0b101,
        compatibility << 4,
    ])
    return box(kind, payload + bytes(19))


def convert(data, sample_entry, extra):
    moov, moov_size = find(data, 0, len(data), b"moov")
    mdat, _ = find(data, 0, len(data), b"mdat")
    if moov < mdat:
        raise ValueError("moov must follow mdat so chunk offsets stay valid")
    path = [(moov, moov_size)]
    for kind in CONTAINERS[1:]:
        parent, parent_size = path[-1]
        path.append(find(data, parent + 8, parent + parent_size, kind))
    stbl, stbl_size = path[-1]
    stsd, stsd_size = find(data, stbl + 8, stbl + stbl_size, b"stsd")
    path.append((stsd, stsd_size))
    entry = stsd + 16
    entry_size = struct.unpack_from(">I", data, entry)[0]
    path.append((entry, entry_size))
    output = bytearray(data)
    if sample_entry:
        output[entry + 4:entry + 8] = sample_entry.encode("ascii")
    insert_at = entry + entry_size
    output[insert_at:insert_at] = extra
    for position, size in path:
        struct.pack_into(">I", output, position, size + len(extra))
    return bytes(output)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--sample-entry")
    parser.add_argument("--colr")
    parser.add_argument("--mdcv", action="store_true")
    parser.add_argument("--clli")
    parser.add_argument("--dolby-vision")
    arguments = parser.parse_args()
    extra = b""
    if arguments.colr:
        extra += colr(arguments.colr)
    if arguments.mdcv:
        extra += mdcv()
    if arguments.clli:
        extra += clli(arguments.clli)
    if arguments.dolby_vision:
        extra += dolby_vision(arguments.dolby_vision)
    data = arguments.input.read_bytes()
    arguments.output.write_bytes(convert(data, arguments.sample_entry, extra))


if __name__ == "__main__":
    main()
