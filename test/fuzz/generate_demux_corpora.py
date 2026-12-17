import argparse
import pathlib
import struct


ROOT = pathlib.Path(__file__).resolve().parents[2]
FUZZ = ROOT / "test" / "fuzz"
FIXTURES = ROOT / "test" / "umbra" / "demux" / "fixtures"


def vint(value):
    for length in range(1, 9):
        maximum = (1 << (7 * length)) - 2
        if value <= maximum:
            encoded = bytearray(value.to_bytes(length, "big"))
            encoded[0] |= 1 << (8 - length)
            return bytes(encoded)
    raise ValueError(value)


def element(identifier, payload):
    return identifier + vint(len(payload)) + payload


def crc32_mpeg(data):
    crc = 0xFFFFFFFF
    for value in data:
        crc ^= value << 24
        for _ in range(8):
            if crc & 0x80000000:
                crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF
            else:
                crc = (crc << 1) & 0xFFFFFFFF
    return crc.to_bytes(4, "big")


def section(table, body):
    length = len(body) + 4
    header = bytes((table, 0xB0 | (length >> 8), length & 0xFF))
    content = header + body
    return content + crc32_mpeg(content)


def flv_tag(tag_type, timestamp, payload):
    size = len(payload)
    header = bytes((tag_type,)) + size.to_bytes(3, "big")
    header += (timestamp & 0xFFFFFF).to_bytes(3, "big") + bytes((timestamp >> 24,))
    return header + b"\x00\x00\x00" + payload + (size + 11).to_bytes(4, "big")


def amf_string(text):
    return b"\x02" + len(text).to_bytes(2, "big") + text.encode()


def amf_number(value):
    return b"\x00" + struct.pack(">d", value)


def amf_members(members):
    body = b""
    for name, value in members:
        body += len(name).to_bytes(2, "big") + name.encode() + value
    return body + b"\x00\x00\x09"


def amf_strict_array(values):
    return b"\x0a" + len(values).to_bytes(4, "big") + b"".join(amf_number(v) for v in values)


def flv_seeds():
    header = b"FLV\x01\x05\x00\x00\x00\x09\x00\x00\x00\x00"
    keyframes = b"\x03" + amf_members(
        [("times", amf_strict_array([0.0, 0.04])), ("filepositions", amf_strict_array([60.0, 90.0]))]
    )
    metadata = amf_string("onMetaData") + b"\x08\x00\x00\x00\x03" + amf_members(
        [
            ("duration", amf_number(0.08)),
            ("width", amf_number(320.0)),
            ("keyframes", keyframes),
        ]
    )
    avcc = bytes.fromhex(
        "01640028ffe1001b67640028acd940780227e5c044000003000400000300c03c60c65801"
        "000668ebe3cb22c0fdf8f800"
    )
    avc_sequence = flv_tag(9, 0, b"\x17\x00\x00\x00\x00" + avcc)
    nal = b"\x00\x00\x00\x08" + b"\x65" * 8
    frames = b"".join(
        flv_tag(9, index * 40, bytes((0x17 if index % 2 == 0 else 0x27, 1, 0, 0, 0)) + nal)
        for index in range(4)
    )
    av1c = bytes.fromhex("81010c000a0b0000000cc4ff6736be4010")
    av1 = b"".join(
        (
            flv_tag(9, 0, b"\x90av01" + av1c),
            flv_tag(9, 0, b"\x91av01" + b"\x32\x04\x01\x02\x03\x04"),
            flv_tag(9, 40, b"\xa1av01" + b"\x32\x04\x01\x02\x03\x04"),
        )
    )
    mp3_frame = bytes((0xFF, 0xFB, 0x90, 0x64)) + bytes(413)
    mp3 = b"".join(flv_tag(8, index * 26, b"\x2f" + mp3_frame) for index in range(3))
    aac = flv_tag(8, 0, b"\xaf\x00\x11\x90") + b"".join(
        flv_tag(8, index * 21, b"\xaf\x01" + bytes(8)) for index in range(4)
    )
    return {
        "script_metadata": metadata,
        "avc_keyframe_index": header + flv_tag(18, 0, metadata) + avc_sequence + frames,
        "avc_tail_probe": header + avc_sequence + frames,
        "enhanced_av1": b"FLV\x01\x01\x00\x00\x00\x09\x00\x00\x00\x00" + av1,
        "mp3_audio": b"FLV\x01\x04\x00\x00\x00\x09\x00\x00\x00\x00" + mp3,
        "aac_audio": b"FLV\x01\x04\x00\x00\x00\x09\x00\x00\x00\x00" + aac,
    }


def wrapped_demux(file_bytes, selector):
    header = bytes((selector,)) + b"AL82" + len(file_bytes).to_bytes(2, "little")
    return header + file_bytes + bytes((0, 1, 2, 3))


PROTECTION_SELECTORS = {
    b"pssh": 0,
    b"sinf": 1,
    b"sgpd": 2,
    b"sbgp": 3,
    b"senc": 4,
    b"saiz": 6,
    b"saio": 7,
}
PIFF_SENC = bytes.fromhex("a2394f525a9b4f14a2446c427c648df4")


def box_payloads(content, fourcc):
    payloads = []
    start = 0
    while (index := content.find(fourcc, start)) >= 4:
        start = index + 4
        size = struct.unpack(">I", content[index - 4:index])[0]
        if size < 8 or index - 4 + size > len(content):
            continue
        payload = content[index + 4:index - 4 + size]
        if fourcc in (b"sgpd", b"sbgp") and payload[4:8] != b"seig":
            continue
        payloads.append(payload)
    return payloads


def playready_object(header_xml):
    record = header_xml.encode("utf-16-le")
    body = struct.pack("<HHH", 1, 1, len(record)) + record
    return struct.pack("<I", len(body) + 4) + body


def protection_seeds():
    seeds = {}
    for fixture in ("cenc_video.mp4", "cbcs_video.mp4", "cbcs_audio.m4a", "key_rotation_video.mp4"):
        content = (FIXTURES / fixture).read_bytes()
        stem = fixture.split(".")[0]
        for fourcc, selector in PROTECTION_SELECTORS.items():
            for index, payload in enumerate(box_payloads(content, fourcc)[:2]):
                name = f"{stem}_{fourcc.decode()}_{index}"
                iv_choice = 0 if stem.startswith("cbcs") else 1
                seeds[name] = bytes((selector, iv_choice)) + payload
        for index, payload in enumerate(box_payloads(content, b"pssh")[:1]):
            box = struct.pack(">I", len(payload) + 8) + b"pssh" + payload
            seeds[f"{stem}_pssh_box_{index}"] = bytes((9, 0)) + box
    piff = bytes.fromhex("00000002") + struct.pack(">I", 1) + bytes(8) + struct.pack(">H", 1) + struct.pack(">HI", 16, 64)
    seeds["piff_senc_subsamples"] = bytes((5, 1)) + PIFF_SENC + piff
    seeds["playready_object"] = bytes((9, 0)) + playready_object(
        '<WRMHEADER xmlns="http://schemas.microsoft.com/DRM/2007/03/PlayReadyHeader" version="4.0.0.0">'
        "<DATA><KID>AAECAwQFBgcICQoLDA0ODw==</KID></DATA></WRMHEADER>")
    seeds["aux_info_iv8_subsamples"] = bytes((8, 8)) + bytes(range(8)) + struct.pack(">HHI", 1, 16, 32)
    return seeds


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-root", type=pathlib.Path, default=FUZZ)
    output = parser.parse_args().output_root
    fixture_seeds = (
        ("fmp4_fragment_fuzzer", "fragmented_sidx_seek", "fragmented_sidx.mp4"),
        ("mp4_demuxer_fuzzer", "progressive_seek", "progressive_faststart.mp4"),
        ("ts_demuxer_fuzzer", "h264_aac_seek", "h264_aac.ts"),
        ("mkv_demuxer_fuzzer", "webm_seek", "webm_vp9_opus.webm"),
        ("flv_demuxer_fuzzer", "h264_aac_seek", "h264_aac.flv"),
    )
    for target, name, fixture in fixture_seeds:
        content = (FIXTURES / fixture).read_bytes()
        write(output / target / "corpus" / name, wrapped_demux(content, 0x20))

    for name, content in flv_seeds().items():
        write(output / "flv_demuxer_fuzzer" / "corpus" / name, wrapped_demux(content, 0x20))

    pssh = bytes.fromhex(
        "010000001077efecc0b24d02ace33c1e52e2fb4b"
        "0000000100112233445566778899aabbccddeeff"
        "0000000401020304"
    )
    write(output / "mp4_demuxer_fuzzer" / "corpus" / "pssh_v1",
          wrapped_demux(pssh, 0))

    pat_body = bytes.fromhex("0001c100000001e100")
    pmt_body = bytes.fromhex("0001c10000e101f0001be101f000")
    write(output / "ts_psi_fuzzer" / "corpus" / "pat", section(0, pat_body))
    write(output / "ts_psi_fuzzer" / "corpus" / "pmt", section(2, pmt_body))
    packets = (FIXTURES / "h264_aac.ts").read_bytes()[:188 * 24]
    write(output / "ts_psi_fuzzer" / "corpus" / "packetized_tables", packets)

    ebml_header = element(bytes.fromhex("1a45dfa3"), element(bytes.fromhex("4282"), b"webm") + element(bytes.fromhex("42f7"), b"\x01"))
    info_payload = element(bytes.fromhex("2ad7b1"), b"\x0f\x42\x40")
    info_payload += element(bytes.fromhex("4489"), bytes.fromhex("4059000000000000"))
    info = element(bytes.fromhex("1549a966"), info_payload)
    track_payload = element(bytes.fromhex("d7"), b"\x01")
    track_payload += element(bytes.fromhex("83"), b"\x01")
    track_payload += element(bytes.fromhex("86"), b"V_VP9")
    track = element(bytes.fromhex("ae"), track_payload)
    tracks = element(bytes.fromhex("1654ae6b"), track)
    cue_positions = element(bytes.fromhex("f7"), b"\x01")
    cue_positions += element(bytes.fromhex("f1"), b"\x00")
    cue_track = element(bytes.fromhex("b7"), cue_positions)
    cue = element(bytes.fromhex("b3"), b"\x00") + cue_track
    cues = element(bytes.fromhex("1c53bb6b"), element(bytes.fromhex("bb"), cue))
    block_payload = element(bytes.fromhex("a1"), bytes.fromhex("8100008000"))
    block_payload += element(bytes.fromhex("9b"), b"\x01")
    block_group = element(bytes.fromhex("a0"), block_payload)
    write(output / "ebml_fuzzer" / "corpus" / "ebml_header", ebml_header)
    write(output / "ebml_fuzzer" / "corpus" / "info_tracks_cues", info + tracks + cues)
    write(output / "ebml_fuzzer" / "corpus" / "block_group", block_group)

    for name, content in protection_seeds().items():
        write(output / "mp4_protection_fuzzer" / "corpus" / name, content)


if __name__ == "__main__":
    main()
