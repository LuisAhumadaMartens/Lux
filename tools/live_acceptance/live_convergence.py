import argparse
import contextlib
import dataclasses
import functools
import http.client
import http.server
import json
import pathlib
import re
import ssl
import statistics
import sys
import threading
import time
import urllib.parse
import urllib.request

import live_frame_latency
from live_acceptance import (Case, CheckFailed, expect_exit, live_samples, media_events,
                             read_evidence, require, run_case)

PLAY_SECONDS = 120
LL_DASH_PLAY_SECONDS = 150
LL_DASH_EDGE_LEAD_MS = round(
    (live_frame_latency.SEGMENT_SECONDS - live_frame_latency.LL_DASH_CHUNK_SECONDS) * 1000)
LL_DASH_TOLERANCE_MS = 500
SETTLED_NS = 10_000_000_000
JOIN_NS = 1_000_000_000
MIN_RATE = 970_000
NORMAL_RATE = 1_000_000
MAX_RATE = 1_030_000
MIN_MOVE_NS = 300_000_000
MAX_DRIFT_NS = 100_000_000
START_SETTINGS = {
    "hls": "hls.live.start_offset_ms",
    "mediamtx-hls": "hls.live.start_offset_ms",
    "ll-hls": "hls.live.start_offset_ms",
    "ll-dash": "dash.live.start_delay_ms",
}
MEDIAMTX_PROTOCOLS = {"mediamtx-hls", "ll-hls"}
MEDIAMTX_READY_SEGMENTS = 4
MEDIAMTX_READY_SECONDS = 30
MIN_ENTRY_OFFSET_MS = 500
MIN_PART_FETCHES = 30
MIN_BLOCKING_RELOADS = 10
LL_HLS_UPSTREAM = "127.0.0.1:8890"
LL_HLS_PATH = re.compile(r"/live/frame-latency/[A-Za-z0-9_]{1,64}\.(m3u8|mp4)")
LL_HLS_QUERY_KEYS = ("session", "cookieCheck", "_HLS_msn", "_HLS_part", "_HLS_skip")
LL_HLS_QUERY_VALUE = re.compile(r"[A-Za-z0-9-]{1,64}")
LL_HLS_COOKIE = re.compile(r"[A-Za-z0-9=;, -]{1,256}")
PIECE_BYTES = 64 * 1024


@dataclasses.dataclass(frozen=True)
class Scenario:
    protocol: str
    target_ms: int
    start_ms: int
    edge_lead_ms: int = 0
    tolerance_ms: int | None = None
    play_seconds: int = PLAY_SECONDS
    entry_lead_ms: int = 0

    @property
    def behind(self):
        return self.start_ms - self.edge_lead_ms > self.target_ms

    @property
    def server(self):
        return "mediamtx" if self.protocol in MEDIAMTX_PROTOCOLS else "loopback"


SCENARIOS = {
    "hls-behind": Scenario("hls", target_ms=4000, start_ms=5000),
    "hls-ahead": Scenario("hls", target_ms=5000, start_ms=3000),
    "ll-dash-behind": Scenario("ll-dash", target_ms=3000, start_ms=5300,
                               edge_lead_ms=LL_DASH_EDGE_LEAD_MS,
                               tolerance_ms=LL_DASH_TOLERANCE_MS,
                               play_seconds=LL_DASH_PLAY_SECONDS),
    "ll-dash-ahead": Scenario("ll-dash", target_ms=4000, start_ms=3300,
                              edge_lead_ms=LL_DASH_EDGE_LEAD_MS,
                              tolerance_ms=LL_DASH_TOLERANCE_MS,
                              play_seconds=LL_DASH_PLAY_SECONDS),
    "mediamtx-hls-behind": Scenario("mediamtx-hls", target_ms=4000, start_ms=6000),
    "mediamtx-hls-ahead": Scenario("mediamtx-hls", target_ms=6000, start_ms=3000),
    "ll-hls-behind": Scenario("ll-hls", target_ms=2500, start_ms=4500,
                              play_seconds=LL_DASH_PLAY_SECONDS,
                              entry_lead_ms=live_frame_latency.SEGMENT_SECONDS * 1000),
    "ll-hls-ahead": Scenario("ll-hls", target_ms=4500, start_ms=1500,
                             play_seconds=LL_DASH_PLAY_SECONDS,
                             entry_lead_ms=live_frame_latency.SEGMENT_SECONDS * 1000),
}


def settings(scenario):
    return {
        "decode.prefer_hardware": "never",
        "live.low_latency.enabled": "true" if scenario.protocol.startswith("ll-") else "false",
        "live.target_latency_ms": str(scenario.target_ms),
        START_SETTINGS[scenario.protocol]: str(scenario.start_ms),
    }


def median_latency(samples, begin_ns, end_ns):
    ages = [sample["latency_ns"] for sample in samples
            if begin_ns <= sample["presentation_ns"] < end_ns]
    require(ages, "no frame was presented in a measured window")
    return statistics.median(ages)


def check_convergence(scenario, records, samples):
    playing = media_events(records, "playing")
    require(playing, "playback did not reach playing")
    after = records[playing[0]:]
    for name in ("waiting", "seeking"):
        found = media_events(after, name)
        require(not found, f"playback raised {name} {len(found)} times after it started")
    targets = {sample.get("target_latency_us") for sample in live_samples(after)}
    require(targets == {scenario.target_ms * 1000},
            f"expected a target latency of {scenario.target_ms} ms, saw {targets} us")
    rates = [(record["t"], record["rate_millionths"]) for record in after
             if record.get("kind") == "clock" and record.get("rate_millionths")]
    outside = sorted({rate for _, rate in rates if not MIN_RATE <= rate <= MAX_RATE})
    require(not outside, f"the clock left the catch-up band: {outside} ppm")
    corrections = [rate for _, rate in rates if rate != NORMAL_RATE]
    side = "faster" if scenario.behind else "slower"
    require(corrections and all((rate > NORMAL_RATE) == scenario.behind for rate in corrections),
            f"expected only {side} than normal corrections, saw {sorted(set(corrections))} ppm")
    require(rates[-1][1] == NORMAL_RATE,
            f"the rate was still {rates[-1][1]} ppm when playback ended")
    last_correction = max(index for index, (_, rate) in enumerate(rates) if rate != NORMAL_RATE)
    settled_ns = rates[last_correction + 1][0]
    end_ns = samples[-1]["presentation_ns"] + 1
    require(end_ns - settled_ns >= SETTLED_NS,
            f"normal speed lasted only {(end_ns - settled_ns) / 1e9:.1f} s before the end")
    start_ns = records[playing[0]]["t"]
    join = median_latency(samples, start_ns, start_ns + JOIN_NS)
    middle_ns = end_ns - SETTLED_NS // 2
    earlier = median_latency(samples, end_ns - SETTLED_NS, middle_ns)
    final = median_latency(samples, middle_ns, end_ns)
    moved = join - final if scenario.behind else final - join
    require(moved >= MIN_MOVE_NS,
            f"the frame latency moved from {join / 1e9:.3f} s to {final / 1e9:.3f} s, "
            f"which is not {MIN_MOVE_NS / 1e9:.1f} s towards the target")
    require(abs(final - earlier) <= MAX_DRIFT_NS,
            f"the frame latency still drifts at normal speed: {earlier / 1e9:.3f} s "
            f"then {final / 1e9:.3f} s")
    if scenario.tolerance_ms is not None:
        error_ms = (final / 1e6) - scenario.target_ms
        require(abs(error_ms) <= scenario.tolerance_ms,
                f"the frame latency settled at {final / 1e9:.3f} s, which is not within "
                f"{scenario.tolerance_ms} ms of the {scenario.target_ms} ms target")
    return {"join_ns": join, "final_ns": final,
            "converged_after_ns": settled_ns - start_ns}


def check_entry(scenario, records):
    playing = media_events(records, "playing")
    require(playing, "playback did not reach playing")
    joined = [sample["live_latency_us"] for sample in live_samples(records[playing[0]:])
              if sample.get("live_latency_us") is not None]
    require(joined, "playback reported no live latency after it started")
    entry_ms = joined[0] / 1000
    offset_ms = entry_ms - scenario.target_ms
    if scenario.behind:
        require(offset_ms >= MIN_ENTRY_OFFSET_MS,
                f"playback joined {entry_ms:.0f} ms behind the edge, not at least "
                f"{MIN_ENTRY_OFFSET_MS} ms behind the {scenario.target_ms} ms target")
    else:
        require(-offset_ms >= MIN_ENTRY_OFFSET_MS,
                f"playback joined {entry_ms:.0f} ms behind the edge, not at least "
                f"{MIN_ENTRY_OFFSET_MS} ms ahead of the {scenario.target_ms} ms target")
    return entry_ms


def ll_hls_request(target):
    path, _, query = target.partition("?")
    if not LL_HLS_PATH.fullmatch(path):
        return None
    try:
        pairs = urllib.parse.parse_qsl(query, keep_blank_values=True,
                                       strict_parsing=bool(query))
    except ValueError:
        return None
    clean = []
    for key, value in pairs:
        if key not in LL_HLS_QUERY_KEYS or not LL_HLS_QUERY_VALUE.fullmatch(value):
            return None
        clean.append((key, value))
    return path + ("?" + urllib.parse.urlencode(clean) if clean else "")


def check_low_latency_requests(deliveries):
    played = [delivery for delivery in deliveries if delivery["status"] == 200]
    parts = [delivery for delivery in played
             if re.search(r"_part[0-9]+\.mp4$", delivery["path"].partition("?")[0])]
    blocking = [delivery for delivery in played if "_HLS_msn=" in delivery["path"]]
    require(len(parts) >= MIN_PART_FETCHES,
            f"playback fetched {len(parts)} LL-HLS parts, not at least {MIN_PART_FETCHES}")
    require(len(blocking) >= MIN_BLOCKING_RELOADS,
            f"playback made {len(blocking)} blocking playlist reloads, not at least "
            f"{MIN_BLOCKING_RELOADS}")
    return {"part_fetches": len(parts), "blocking_reloads": len(blocking)}


class LowLatencyProxy(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 10

    def __init__(self, *args, upstream_context, deliveries, **kwargs):
        self.upstream_context = upstream_context
        self.deliveries = deliveries
        super().__init__(*args, **kwargs)

    def log_message(self, format, *args):
        pass

    def do_GET(self):
        target = ll_hls_request(self.path)
        if target is None:
            self.send_error(404)
            return
        headers = {}
        cookie = self.headers.get("Cookie")
        if cookie and LL_HLS_COOKIE.fullmatch(cookie):
            headers["Cookie"] = cookie
        connection = http.client.HTTPSConnection(LL_HLS_UPSTREAM, timeout=30,
                                                 context=self.upstream_context)
        try:
            connection.request("GET", target, headers=headers)
            response = connection.getresponse()
            self.send_response_only(response.status)
            self.send_header("Connection", "close")
            media_type = response.getheader("Content-Type")
            if media_type:
                self.send_header("Content-Type", media_type)
            location = ll_hls_request(response.getheader("Location") or "")
            if location is not None:
                self.send_header("Location", location)
            for value in response.headers.get_all("Set-Cookie") or []:
                if LL_HLS_COOKIE.fullmatch(value):
                    self.send_header("Set-Cookie", value)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            while True:
                piece = response.read1(PIECE_BYTES)
                if not piece:
                    self.wfile.write(b"0\r\n\r\n")
                    break
                self.wfile.write(f"{len(piece):x}\r\n".encode() + piece + b"\r\n")
                self.wfile.flush()
            self.deliveries.append({"path": target, "status": response.status})
        except (http.client.HTTPException, OSError):
            self.close_connection = True
        finally:
            connection.close()


class ProxyServer(http.server.ThreadingHTTPServer):
    daemon_threads = False


@contextlib.contextmanager
def recorded_ll_hls_origin(directory, ca_bundle=None):
    require(ca_bundle is not None, "the LL-HLS scenarios need --ca-bundle")
    certificate = pathlib.Path(ca_bundle)
    upstream_context = ssl.create_default_context(cafile=str(certificate))
    serving = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    serving.load_cert_chain(certificate, certificate.with_name("server.key"))
    deliveries = []
    handler = functools.partial(LowLatencyProxy, upstream_context=upstream_context,
                                deliveries=deliveries)
    with live_frame_latency.ll_hls_origin(directory, ca_bundle):
        try:
            with ProxyServer(("127.0.0.1", 0), handler) as server:
                server.socket = serving.wrap_socket(server.socket, server_side=True)
                thread = threading.Thread(target=server.serve_forever)
                thread.start()
                try:
                    yield (f"https://127.0.0.1:{server.server_port}"
                           "/live/frame-latency/index.m3u8")
                finally:
                    server.shutdown()
                    thread.join()
        finally:
            (directory / "origin.jsonl").write_text(
                "".join(json.dumps(delivery) + "\n" for delivery in deliveries),
                encoding="utf-8")


def published_segments(playlist):
    count = 0
    gap = False
    segment = False
    for line in playlist.splitlines():
        line = line.strip()
        if line == "#EXT-X-GAP":
            gap = True
        elif line.startswith("#EXTINF:"):
            segment = True
        elif segment and line and not line.startswith("#"):
            count += 0 if gap else 1
            gap = False
            segment = False
    return count


def first_variant(playlist):
    for line in playlist.splitlines():
        if line and not line.startswith("#"):
            return line
    return None


def wait_for_segments(url, ca_bundle, count=MEDIAMTX_READY_SEGMENTS,
                      timeout_s=MEDIAMTX_READY_SECONDS):
    context = ssl.create_default_context(cafile=ca_bundle)
    deadline = time.monotonic() + timeout_s
    found = 0
    while time.monotonic() < deadline:
        try:
            with urllib.request.urlopen(url, context=context, timeout=10) as response:
                playlist = response.read().decode("utf-8")
            variant = first_variant(playlist)
            if variant is not None and "#EXT-X-STREAM-INF" in playlist:
                with urllib.request.urlopen(urllib.parse.urljoin(url, variant),
                                            context=context, timeout=10) as response:
                    playlist = response.read().decode("utf-8")
            found = published_segments(playlist)
            if found >= count:
                return
        except OSError:
            pass
        time.sleep(0.5)
    raise CheckFailed(f"{url} published {found} of {count} segments within {timeout_s} s")


ORIGINS = {
    "hls": live_frame_latency.hls_origin,
    "mediamtx-hls": live_frame_latency.mediamtx_hls_origin,
    "ll-hls": recorded_ll_hls_origin,
    "ll-dash": live_frame_latency.ll_dash_origin,
}


def selected(names, server):
    return names or [name for name, scenario in SCENARIOS.items() if scenario.server == server]


def run(lux_cli, directory, name, ca_bundle=None):
    scenario = SCENARIOS[name]
    directory.mkdir(parents=True, exist_ok=True)
    report = directory / "convergence.json"
    report.unlink(missing_ok=True)
    origin = ORIGINS[scenario.protocol]
    with origin(directory, ca_bundle) as url:
        if scenario.server == "mediamtx":
            wait_for_segments(url, ca_bundle)
        case = Case(
            name=name, url=url, timeout_s=scenario.play_seconds + 30,
            steps=[{"do": "play"},
                   {"after": {"ms": scenario.play_seconds * 1000}, "do": "quit"}],
            settings=settings(scenario),
            check=lambda result, records: expect_exit(result, 0),
            arguments=["--ca-bundle", str(ca_bundle)] if ca_bundle else [],
        )
        outcome = run_case(lux_cli, case, directory)
        require(outcome["passed"], outcome.get("reason", "live playback failed"))
    source = read_evidence((directory / "source.jsonl").read_text(encoding="utf-8"))
    records = read_evidence((directory / "evidence.jsonl").read_text(encoding="utf-8"))
    samples = live_frame_latency.frame_latencies(
        records, {record["frame"]: record["source_ns"] for record in source})
    result = check_convergence(scenario, records, samples)
    if scenario.server == "mediamtx":
        result["entry_ms"] = check_entry(scenario, records)
    if scenario.protocol == "ll-hls":
        result.update(check_low_latency_requests(read_evidence(
            (directory / "origin.jsonl").read_text(encoding="utf-8"))))
    report.write_text(json.dumps({"scenario": name, **dataclasses.asdict(scenario), **result},
                                 indent=2) + "\n", encoding="utf-8")
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Start desktop live playback off target and check that latency converges.")
    parser.add_argument("lux_cli")
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--scenario", action="append", choices=SCENARIOS,
                        help="run only this scenario; repeat to run several")
    parser.add_argument("--server", choices=("loopback", "mediamtx"), default="loopback",
                        help="run the scenarios of this origin when no scenario is named")
    parser.add_argument("--ca-bundle", type=pathlib.Path,
                        help="certificate that signs the low-latency HLS origin")
    args = parser.parse_args(argv)
    failed = False
    for name in selected(args.scenario, args.server):
        try:
            report = run(args.lux_cli, args.output / name, name, args.ca_bundle)
            print(report.read_text(encoding="utf-8"), end="", flush=True)
        except (CheckFailed, OSError, ValueError) as error:
            print(f"Live convergence {name}: {error}", file=sys.stderr, flush=True)
            failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
