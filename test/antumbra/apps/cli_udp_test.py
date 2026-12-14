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
DEADLINE_SECONDS = 45
PRESENTED_FRAMES = 10
MULTICAST_GROUP = "239.255.42.97"


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def transport_datagrams(media):
    size = TS_PACKET * DATAGRAM_PACKETS
    usable = len(media) - len(media) % TS_PACKET
    return [media[i:i + size] for i in range(0, usable, size)]


class RtpSequence:
    def __init__(self, payloads, ssrc):
        self.payloads = payloads
        self.ssrc = ssrc
        self.counter = 0

    def packet(self, counter):
        payload = self.payloads[counter % len(self.payloads)]
        header = struct.pack(">BBHII", 0x80, 33, counter & 0xFFFF,
                             counter * 900, self.ssrc)
        return header + payload

    def next_batch(self, count):
        batch = []
        end = self.counter + count
        while self.counter < end:
            counter = self.counter
            if counter % 50 == 10:
                batch.extend([self.packet(counter + 1), self.packet(counter)])
                self.counter += 2
            elif counter % 50 == 30:
                self.counter += 1
            else:
                batch.append(self.packet(counter))
                self.counter += 1
        return batch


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


def sender(batches, destination, interface=None):
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    if interface is not None:
        udp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF,
                       socket.inet_aton(interface))
        udp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)

    def send():
        for datagram in batches(64):
            udp.sendto(datagram, destination)

    return send


def cycling(datagrams):
    position = [0]

    def batches(count):
        batch = []
        for _ in range(count):
            batch.append(datagrams[position[0] % len(datagrams)])
            position[0] += 1
        return batch

    return batches


def main():
    executable = str(pathlib.Path(sys.argv[1]).resolve())
    media = pathlib.Path(sys.argv[2]).read_bytes()
    with tempfile.TemporaryDirectory(prefix="lux-cli-udp-") as directory:
        root = pathlib.Path(directory)

        port = free_port()
        log = root / "udp.jsonl"
        output = play(executable, f"udp://@127.0.0.1:{port}",
                      sender(cycling(transport_datagrams(media)), ("127.0.0.1", port)), log)
        check("udp", log, output)

        port = free_port()
        log = root / "rtp.jsonl"
        output = play(
            executable, f"rtp://@127.0.0.1:{port}",
            sender(RtpSequence(transport_datagrams(media), 0x1234).next_batch,
                   ("127.0.0.1", port)),
            log)
        check("rtp", log, output)

        port = free_port()
        log = root / "multicast.jsonl"
        try:
            multicast = sender(cycling(transport_datagrams(media)),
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
