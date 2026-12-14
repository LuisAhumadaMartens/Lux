import json
import pathlib
import socket
import struct
import subprocess
import sys
import tempfile
import time

TS_PACKET = 188
DATAGRAM_PACKETS = 7
DEADLINE_SECONDS = 60
FRAME_TICKS = 3000
PASSES = 40
PREBUFFER_BYTES = 262144
PRESENTED_FRAMES = 10
MULTICAST_GROUP = "239.255.42.97"


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def read_timestamp(packet, position):
    return (((packet[position] >> 1) & 7) << 30 | packet[position + 1] << 22 |
            (packet[position + 2] >> 1) << 15 | packet[position + 3] << 7 |
            (packet[position + 4] >> 1))


def write_timestamp(packet, position, value, marker):
    packet[position] = marker << 4 | ((value >> 30) & 7) << 1 | 1
    packet[position + 1] = (value >> 22) & 0xFF
    packet[position + 2] = ((value >> 15) & 0x7F) << 1 | 1
    packet[position + 3] = (value >> 7) & 0xFF
    packet[position + 4] = (value & 0x7F) << 1 | 1


def payload_position(packet):
    adaptation = (packet[3] >> 4) & 3
    return 5 + packet[4] if adaptation & 2 else 4


def pes_timestamps(packet):
    position = payload_position(packet)
    if (packet[3] >> 4) & 1 and packet[1] & 0x40 and \
            packet[position:position + 3] == b"\x00\x00\x01":
        flags = packet[position + 7] >> 6
        return position, flags
    return None


def clip_span_ticks(media):
    stamps = []
    for index in range(0, len(media), TS_PACKET):
        found = pes_timestamps(media[index:index + TS_PACKET])
        if found and found[1] & 2:
            stamps.append(read_timestamp(media, index + found[0] + 9))
    return max(stamps) - min(stamps) + FRAME_TICKS


def restamped_stream(media, passes):
    packets = [media[i:i + TS_PACKET]
               for i in range(0, len(media) - len(media) % TS_PACKET, TS_PACKET)]
    span = clip_span_ticks(media)
    counters = {}
    stream = bytearray()
    for index in range(passes):
        offset = index * span
        for original in packets:
            packet = bytearray(original)
            pid = (packet[1] & 0x1F) << 8 | packet[2]
            adaptation = (packet[3] >> 4) & 3
            if adaptation & 2 and packet[4] >= 7 and packet[5] & 0x10:
                base = (packet[6] << 25 | packet[7] << 17 | packet[8] << 9 |
                        packet[9] << 1 | packet[10] >> 7)
                base = (base + offset) & ((1 << 33) - 1)
                packet[6] = (base >> 25) & 0xFF
                packet[7] = (base >> 17) & 0xFF
                packet[8] = (base >> 9) & 0xFF
                packet[9] = (base >> 1) & 0xFF
                packet[10] = (base & 1) << 7 | (packet[10] & 0x7F)
            found = pes_timestamps(packet)
            if found:
                position, flags = found
                if flags & 2:
                    value = read_timestamp(packet, position + 9) + offset
                    write_timestamp(packet, position + 9, value,
                                    3 if flags == 3 else 2)
                if flags == 3:
                    value = read_timestamp(packet, position + 14) + offset
                    write_timestamp(packet, position + 14, value, 1)
            if adaptation & 1:
                packet[3] = (packet[3] & 0xF0) | (counters.get(pid, 0) & 0x0F)
                counters[pid] = counters.get(pid, 0) + 1
            else:
                packet[3] = (packet[3] & 0xF0) | ((counters.get(pid, 0) - 1) & 0x0F)
            stream.extend(packet)
    return bytes(stream), span


def transport_datagrams(stream):
    size = TS_PACKET * DATAGRAM_PACKETS
    usable = len(stream) - len(stream) % TS_PACKET
    return [stream[i:i + size] for i in range(0, usable, size)]


def rtp_datagrams(payloads, ssrc):
    packets = [struct.pack(">BBHII", 0x80, 33, index & 0xFFFF, index * 900, ssrc)
               + payload for index, payload in enumerate(payloads)]
    result = []
    index = 0
    while index < len(packets):
        if index % 50 == 10 and index + 1 < len(packets):
            result.extend([packets[index + 1], packets[index]])
            index += 2
        elif index % 50 == 30:
            index += 1
        else:
            result.append(packets[index])
            index += 1
    return result


def read_records(path):
    try:
        lines = path.read_text().splitlines()
    except FileNotFoundError:
        return []
    records = []
    for line in lines:
        try:
            records.append(json.loads(line))
        except json.JSONDecodeError:
            pass
    return records


def presented_frames(records):
    return sum(1 for r in records if r.get("kind") == "video_presented")


def play(executable, url, send, log):
    process = subprocess.Popen(
        [executable, "--headless", "--evidence", str(log), url],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        deadline = time.monotonic() + DEADLINE_SECONDS
        while time.monotonic() < deadline:
            if process.poll() is not None:
                break
            send()
            if presented_frames(read_records(log)) >= PRESENTED_FRAMES:
                break
            time.sleep(0.02)
    finally:
        if process.poll() is None:
            process.kill()
        output, _ = process.communicate(timeout=30)
    return output


def check(name, log, output):
    records = read_records(log)
    events = [r["event"] for r in records if r.get("kind") == "media_event"]
    if presented_frames(records) < PRESENTED_FRAMES:
        raise SystemExit(f"{name}: too few presented frames\n{output}")
    for event in ("loadedmetadata", "playing"):
        if event not in events:
            raise SystemExit(f"{name}: no {event} event in {events}\n{output}")
    if "error" in events:
        raise SystemExit(f"{name}: playback reported an error\n{output}")
    if "LUX-" in output:
        raise SystemExit(f"{name}: the player reported {output}")
    for text in ("127.0.0.1", MULTICAST_GROUP):
        if text in log.read_text():
            raise SystemExit(f"{name}: the log contains {text}")


class Pacer:
    def __init__(self, datagrams, bytes_per_second):
        self.datagrams = datagrams
        self.bytes_per_second = bytes_per_second
        self.started = time.monotonic()
        self.sent = 0
        self.sent_bytes = 0

    def due(self):
        allowed = PREBUFFER_BYTES + (
            time.monotonic() - self.started) * self.bytes_per_second
        batch = []
        while self.sent_bytes < allowed and self.sent < len(self.datagrams):
            datagram = self.datagrams[self.sent]
            batch.append(datagram)
            self.sent += 1
            self.sent_bytes += len(datagram)
        return batch


def sender(batches, destination, interface=None):
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    if interface is not None:
        udp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF,
                       socket.inet_aton(interface))
        udp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)

    def send():
        for datagram in batches():
            udp.sendto(datagram, destination)

    return send


def main():
    executable = str(pathlib.Path(sys.argv[1]).resolve())
    media = pathlib.Path(sys.argv[2]).read_bytes()
    stream, span = restamped_stream(media, PASSES)
    rate = len(media) / (span / 90000)
    payloads = transport_datagrams(stream)
    with tempfile.TemporaryDirectory(prefix="lux-cli-udp-") as directory:
        root = pathlib.Path(directory)

        port = free_port()
        log = root / "udp.jsonl"
        output = play(executable, f"udp://@127.0.0.1:{port}",
                      sender(Pacer(payloads, rate).due, ("127.0.0.1", port)), log)
        check("udp", log, output)

        port = free_port()
        log = root / "rtp.jsonl"
        output = play(
            executable, f"rtp://@127.0.0.1:{port}",
            sender(Pacer(rtp_datagrams(payloads, 0x1234), rate).due,
                   ("127.0.0.1", port)),
            log)
        check("rtp", log, output)

        port = free_port()
        log = root / "multicast.jsonl"
        try:
            multicast = sender(Pacer(payloads, rate).due,
                               (MULTICAST_GROUP, port), "127.0.0.1")
        except OSError as error:
            print(f"multicast skipped: {error}")
            return
        output = play(
            executable,
            f"udp://@{MULTICAST_GROUP}:{port}?interface=127.0.0.1",
            multicast, log)
        check("multicast", log, output)


if __name__ == "__main__":
    main()
