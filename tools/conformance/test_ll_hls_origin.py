import threading
import unittest
import urllib.error
import urllib.request

import ll_hls_origin

PACKETS_PER_SEGMENT = 40


def segment(seed):
    packet = bytes([0x47]) + bytes([seed]) * (ll_hls_origin.PACKET_BYTES - 1)
    return packet * PACKETS_PER_SEGMENT


def fetch(origin, path, headers=None):
    request = urllib.request.Request(origin.url(path), headers=headers or {})
    try:
        with urllib.request.urlopen(request, timeout=10) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as error:
        with error:
            return error.code, error.read()


def make_origin(**keywords):
    return ll_hls_origin.LowLatencyOrigin([segment(1), segment(2)], **keywords)


class Blocked(threading.Thread):
    def __init__(self, origin, path):
        super().__init__()
        self.origin = origin
        self.path = path
        self.result = None

    def run(self):
        self.result = fetch(self.origin, self.path)

    def wait_until_blocked(self):
        with self.origin.condition:
            self.origin.condition.wait_for(lambda: self.origin.waiting > 0, 10)


class OversleepingClock:
    def __init__(self, overshoot):
        self.now = 0.0
        self.overshoot = overshoot
        self.sleeps = []

    def time(self):
        return self.now

    def sleep(self, seconds):
        self.sleeps.append(seconds)
        self.now += seconds + self.overshoot


class LinkTest(unittest.TestCase):
    def transfer(self, link, chunks, size):
        ready_at = None
        for _ in range(chunks):
            ready_at = link.carry(size, ready_at)

    def link(self, clock, bits_per_second=1000000):
        link = ll_hls_origin.Link(((0.0, bits_per_second),), clock.time,
                                  clock.sleep)
        link.start()
        return link

    def test_takes_the_time_the_rate_allows(self):
        clock = OversleepingClock(overshoot=0.0)
        self.transfer(self.link(clock), chunks=20, size=1250)
        self.assertAlmostEqual(clock.now, 0.2)

    def test_late_wakeups_do_not_lower_the_rate_of_a_response(self):
        clock = OversleepingClock(overshoot=0.015)
        self.transfer(self.link(clock), chunks=20, size=1250)
        self.assertGreaterEqual(clock.now, 0.2)
        self.assertLessEqual(clock.now, 0.2 + 0.015 + 1e-9)

    def test_does_not_sleep_while_behind_schedule(self):
        clock = OversleepingClock(overshoot=0.025)
        self.transfer(self.link(clock), chunks=4, size=1250)
        self.assertEqual(len(clock.sleeps), 2)
        self.assertTrue(all(delay > 0 for delay in clock.sleeps))

    def test_an_idle_link_saves_no_credit_for_the_next_response(self):
        clock = OversleepingClock(overshoot=0.0)
        link = self.link(clock)
        self.transfer(link, chunks=1, size=1250)
        clock.now += 1.0
        started = clock.now
        self.transfer(link, chunks=1, size=1250)
        self.assertAlmostEqual(clock.now - started, 0.01)


class LateEvent:
    def __init__(self, origin, overshoots):
        self.origin = origin
        self.overshoots = list(overshoots)
        self.now = 0.0
        self.published_at = []

    def time(self):
        return self.now

    def wait(self, timeout):
        while len(self.published_at) < self.origin.published:
            self.published_at.append(self.now)
        if not self.overshoots:
            return True
        self.now += timeout + self.overshoots.pop(0)
        return False

    def set(self):
        self.overshoots.clear()


class PacerTest(unittest.TestCase):
    def published_at(self, overshoots):
        with make_origin() as origin:
            event = LateEvent(origin, overshoots)
            origin.closing = event
            origin._pace(0.5, event.time)
        return event.published_at

    def assert_times(self, actual, expected):
        self.assertEqual(len(actual), len(expected))
        for at, due in zip(actual, expected):
            self.assertAlmostEqual(at, due)

    def test_publishes_a_part_every_interval(self):
        self.assert_times(self.published_at([0.0] * 4), [0.5, 1.0, 1.5, 2.0])

    def test_late_wakeups_do_not_delay_later_parts(self):
        self.assert_times(self.published_at([0.07] * 4),
                          [0.57, 1.07, 1.57, 2.07])

    def test_catches_up_on_every_part_a_long_stall_made_due(self):
        self.assert_times(self.published_at([1.2, 0.0, 0.0, 0.0]),
                          [1.7, 1.7, 1.7, 2.0])


class PlaylistTest(unittest.TestCase):
    def test_lists_published_parts_and_a_preload_hint(self):
        with make_origin() as origin:
            origin.publish(5)
            status, body = fetch(origin, "/index.m3u8")
        text = body.decode()
        self.assertEqual(status, 200)
        self.assertIn("CAN-BLOCK-RELOAD=YES", text)
        self.assertIn("PART-HOLD-BACK=1.5", text)
        self.assertEqual(text.count("#EXT-X-PART:"), 5)
        self.assertEqual(text.count("#EXTINF"), 6 + 1)
        self.assertIn('#EXT-X-PRELOAD-HINT:TYPE=PART,URI="part.7.1.ts"', text)
        self.assertNotIn("#EXT-X-ENDLIST", text)

    def test_ends_once_every_part_is_published(self):
        with make_origin() as origin:
            origin.publish(100)
            _, body = fetch(origin, "/index.m3u8")
        text = body.decode()
        self.assertIn("#EXT-X-ENDLIST", text)
        self.assertNotIn("PRELOAD-HINT", text)
        self.assertEqual(text.count("#EXTINF"), 6 + 2)

    def test_advertises_the_requested_part_hold_back(self):
        with make_origin() as origin:
            self.assertIn("PART-HOLD-BACK=1.5", origin.render_playlist())
        with make_origin(part_hold_back_seconds=4.0) as origin:
            self.assertIn("PART-HOLD-BACK=4.0", origin.render_playlist())

    def test_omits_blocking_and_skip_advertisements_on_request(self):
        with make_origin(can_block_reload=False, can_skip=False) as origin:
            _, body = fetch(origin, "/index.m3u8")
        text = body.decode()
        self.assertNotIn("CAN-BLOCK-RELOAD", text)
        self.assertNotIn("CAN-SKIP-UNTIL", text)

    def test_delta_update_skips_segments_older_than_the_boundary(self):
        with make_origin() as origin:
            origin.publish(8)
            _, full = fetch(origin, "/index.m3u8")
            _, delta = fetch(origin, "/index.m3u8?_HLS_skip=YES")
        self.assertIn("#EXT-X-SKIP:SKIPPED-SEGMENTS=2", delta.decode())
        full_lines = full.decode().splitlines()
        delta_lines = delta.decode().splitlines()
        self.assertEqual(
            [line for line in full_lines if line.startswith("#EXTINF")][2:],
            [line for line in delta_lines if line.startswith("#EXTINF")])
        self.assertEqual(len(full_lines) - 2 * 2, len(delta_lines) - 1)

    def test_delta_update_is_not_offered_below_the_boundary(self):
        with make_origin() as origin:
            _, delta = fetch(origin, "/index.m3u8?_HLS_skip=YES")
        self.assertNotIn("EXT-X-SKIP", delta.decode())


class BlockingReloadTest(unittest.TestCase):
    def test_holds_the_reply_until_the_part_is_published(self):
        with make_origin() as origin:
            origin.publish(2)
            blocked = Blocked(origin, "/index.m3u8?_HLS_msn=6&_HLS_part=2")
            blocked.start()
            blocked.wait_until_blocked()
            self.assertIsNone(blocked.result)
            origin.publish(1)
            blocked.join(10)
        status, body = blocked.result
        self.assertEqual(status, 200)
        self.assertIn('URI="part.6.2.ts"', body.decode())

    def test_holds_the_reply_for_a_segment_until_it_completes(self):
        with make_origin() as origin:
            origin.publish(3)
            blocked = Blocked(origin, "/index.m3u8?_HLS_msn=6")
            blocked.start()
            blocked.wait_until_blocked()
            origin.publish(1)
            blocked.join(10)
        self.assertIn("seg.6.ts", blocked.result[1].decode())

    def test_answers_at_once_when_the_part_exists(self):
        with make_origin() as origin:
            origin.publish(4)
            status, _ = fetch(origin, "/index.m3u8?_HLS_msn=6&_HLS_part=1")
        self.assertEqual(status, 200)

    def test_answers_400_beyond_the_advance_limit(self):
        with make_origin() as origin:
            status, _ = fetch(origin, "/index.m3u8?_HLS_msn=9&_HLS_part=0")
        self.assertEqual(status, 400)

    def test_answers_503_after_the_block_timeout(self):
        with make_origin(block_timeout_seconds=0.05) as origin:
            status, _ = fetch(origin, "/index.m3u8?_HLS_msn=7&_HLS_part=0")
        self.assertEqual(status, 503)

    def test_ignores_blocking_directives_when_not_advertised(self):
        with make_origin(can_block_reload=False) as origin:
            status, _ = fetch(origin, "/index.m3u8?_HLS_msn=7&_HLS_part=3")
        self.assertEqual(status, 200)

    def test_answers_immediately_after_the_stream_ended(self):
        with make_origin() as origin:
            origin.publish(100)
            status, body = fetch(origin, "/index.m3u8?_HLS_msn=7&_HLS_part=3")
        self.assertEqual(status, 200)
        self.assertIn("#EXT-X-ENDLIST", body.decode())


class FaultTest(unittest.TestCase):
    def test_replies_with_the_scripted_status_on_the_nth_blocking_request(self):
        faults = [ll_hls_origin.Fault("blocking", 2, status=503)]
        with make_origin(faults=faults) as origin:
            origin.publish(4)
            first, _ = fetch(origin, "/index.m3u8?_HLS_msn=6&_HLS_part=0")
            second, _ = fetch(origin, "/index.m3u8?_HLS_msn=6&_HLS_part=1")
            third, _ = fetch(origin, "/index.m3u8?_HLS_msn=6&_HLS_part=2")
        self.assertEqual((first, second, third), (200, 503, 200))
        requests = origin.playlist_requests()
        self.assertEqual([request.status for request in requests], [200, 503, 200])
        timestamps = [value for request in requests
                      for value in (request.received_at_ns, request.replied_at_ns)]
        self.assertEqual(timestamps, sorted(timestamps))

    def test_holds_a_scripted_503_until_two_more_parts_are_published(self):
        faults = [ll_hls_origin.Fault("blocking", 1, status=503, hold_parts=2)]
        path = "/index.m3u8?_HLS_msn=6&_HLS_part=2"
        with make_origin(faults=faults) as origin:
            origin.publish(2)
            blocked = Blocked(origin, path)
            blocked.start()
            blocked.wait_until_blocked()
            origin.publish(1)
            with origin.condition:
                self.assertIsNone(origin.playlist_requests()[0].status)
            origin.publish(1)
            blocked.join(10)
            self.assertEqual(blocked.result[0], 503)
            self.assertEqual(origin.playlist_requests()[0].parts_published_during_fault, 2)
            self.assertEqual(fetch(origin, path)[0], 200)

    def test_inflates_the_skipped_count_of_the_nth_delta_reply(self):
        faults = [ll_hls_origin.Fault("delta", 1, extra_skipped=50)]
        with make_origin(faults=faults) as origin:
            origin.publish(8)
            _, first = fetch(origin, "/index.m3u8?_HLS_skip=YES")
            _, second = fetch(origin, "/index.m3u8?_HLS_skip=YES")
        self.assertIn("SKIPPED-SEGMENTS=52", first.decode())
        self.assertIn("SKIPPED-SEGMENTS=2", second.decode())

    def test_counts_delta_requests_only_when_a_skip_is_possible(self):
        faults = [ll_hls_origin.Fault("delta", 1, extra_skipped=50)]
        with make_origin(faults=faults) as origin:
            _, early = fetch(origin, "/index.m3u8?_HLS_skip=YES")
            origin.publish(8)
            _, later = fetch(origin, "/index.m3u8?_HLS_skip=YES")
        self.assertNotIn("EXT-X-SKIP", early.decode())
        self.assertIn("SKIPPED-SEGMENTS=52", later.decode())


class MediaTest(unittest.TestCase):
    def test_parts_add_up_to_their_segment(self):
        with make_origin() as origin:
            origin.publish(8)
            parts = b"".join(
                fetch(origin, f"/part.6.{part}.ts")[1] for part in range(4))
            _, whole = fetch(origin, "/seg.6.ts")
        self.assertEqual(parts, segment(1))
        self.assertEqual(whole, segment(1))

    def test_parts_are_cut_on_packet_boundaries(self):
        with make_origin() as origin:
            origin.publish(8)
            sizes = [len(fetch(origin, f"/part.7.{part}.ts")[1])
                     for part in range(4)]
        self.assertTrue(all(size % ll_hls_origin.PACKET_BYTES == 0 for size in sizes))

    def test_unpublished_media_is_missing(self):
        with make_origin() as origin:
            origin.publish(5)
            part, _ = fetch(origin, "/part.7.1.ts")
            incomplete, _ = fetch(origin, "/seg.7.ts")
            unknown, _ = fetch(origin, "/other.ts")
        self.assertEqual((part, incomplete, unknown), (404, 404, 404))

    def test_marks_a_request_for_the_hinted_part_as_early(self):
        with make_origin() as origin:
            origin.publish(5)
            hinted, _ = fetch(origin, "/part.7.1.ts")
            listed, _ = fetch(origin, "/part.7.0.ts")
            later, _ = fetch(origin, "/part.7.2.ts")
            early = [request.early for request in origin.requests]
        self.assertEqual((hinted, listed, later), (404, 200, 404))
        self.assertEqual(early, [True, False, False])

    def test_holds_the_hinted_part_until_it_is_published(self):
        with make_origin(hold_hinted_parts=True) as origin:
            origin.publish(5)
            blocked = Blocked(origin, "/part.7.1.ts")
            blocked.start()
            blocked.wait_until_blocked()
            self.assertIsNone(blocked.result)
            origin.publish(1)
            blocked.join(10)
            _, whole = fetch(origin, "/part.7.1.ts")
        self.assertEqual(blocked.result, (200, whole))
        self.assertTrue(origin.requests[0].early)

    def test_a_held_part_is_missing_after_the_block_timeout(self):
        with make_origin(hold_hinted_parts=True,
                         block_timeout_seconds=0.05) as origin:
            origin.publish(5)
            status, _ = fetch(origin, "/part.7.1.ts")
        self.assertEqual(status, 404)

    def test_history_segments_repeat_the_first_segment(self):
        with make_origin() as origin:
            _, body = fetch(origin, "/history.ts")
        self.assertEqual(body, segment(1))

    def test_serves_byte_ranges(self):
        with make_origin() as origin:
            origin.publish(8)
            status, body = fetch(origin, "/seg.6.ts", {"Range": "bytes=0-187"})
        self.assertEqual(status, 206)
        self.assertEqual(len(body), ll_hls_origin.PACKET_BYTES)

    def test_records_every_request_in_order(self):
        with make_origin() as origin:
            origin.publish(4)
            fetch(origin, "/index.m3u8?_HLS_msn=6&_HLS_part=0&_HLS_skip=YES")
            fetch(origin, "/part.6.0.ts")
        playlist = origin.playlist_requests()
        self.assertEqual(len(playlist), 1)
        self.assertEqual(playlist[0].directives(), {
            "_HLS_msn": "6", "_HLS_part": "0", "_HLS_skip": "YES"})
        self.assertEqual(origin.media_requests(), ["/part.6.0.ts"])


class RenditionTest(unittest.TestCase):
    def make(self, **keywords):
        return ll_hls_origin.LowLatencyOrigin(
            None, renditions=[[segment(1), segment(2)], [segment(3), segment(4)]],
            **keywords)

    def test_the_multivariant_playlist_lists_every_rendition(self):
        with self.make() as origin:
            status, body = fetch(origin, "/master.m3u8")
        lines = body.decode().splitlines()
        self.assertEqual(status, 200)
        self.assertEqual(
            [line for line in lines if not line.startswith("#")],
            ["r0/index.m3u8", "r1/index.m3u8"])
        self.assertEqual(
            sum(line.startswith("#EXT-X-STREAM-INF:") for line in lines), 2)

    def test_each_rendition_serves_its_own_media(self):
        with self.make() as origin:
            origin.publish(8)
            _, first = fetch(origin, "/r0/part.6.0.ts")
            _, second = fetch(origin, "/r1/part.6.0.ts")
            _, history = fetch(origin, "/r1/history.ts")
        self.assertEqual(first[1], 1)
        self.assertEqual(second[1], 3)
        self.assertEqual(history[1], 3)

    def test_a_playlist_reports_the_other_renditions(self):
        with self.make() as origin:
            origin.publish(5)
            _, body = fetch(origin, "/r0/index.m3u8")
        reports = [line for line in body.decode().splitlines()
                   if line.startswith("#EXT-X-RENDITION-REPORT:")]
        self.assertEqual(reports, [
            '#EXT-X-RENDITION-REPORT:URI="../r1/index.m3u8",'
            "LAST-MSN=7,LAST-PART=0"])

    def test_reports_can_be_left_out(self):
        with self.make(rendition_reports=False) as origin:
            origin.publish(5)
            _, body = fetch(origin, "/r0/index.m3u8")
        self.assertNotIn("RENDITION-REPORT", body.decode())

    def test_a_blocking_request_waits_for_the_shared_timeline(self):
        with self.make() as origin:
            origin.publish(4)
            blocked = Blocked(origin, "/r1/index.m3u8?_HLS_msn=7&_HLS_part=0")
            blocked.start()
            blocked.wait_until_blocked()
            origin.publish()
            blocked.join(10)
        self.assertEqual(blocked.result[0], 200)

    def test_requests_record_their_rendition(self):
        with self.make() as origin:
            origin.publish(4)
            fetch(origin, "/r1/index.m3u8")
            fetch(origin, "/master.m3u8")
        self.assertEqual(
            [(request.rendition, request.is_multivariant())
             for request in origin.playlist_requests()],
            [(1, False), (0, True)])


class PacingTest(unittest.TestCase):
    def test_paced_publication_runs_to_the_end(self):
        with make_origin() as origin:
            origin.start_pacing(0.001)
            blocked = Blocked(origin, "/index.m3u8?_HLS_msn=7&_HLS_part=3")
            blocked.start()
            blocked.join(10)
        self.assertEqual(blocked.result[0], 200)


if __name__ == "__main__":
    unittest.main()
