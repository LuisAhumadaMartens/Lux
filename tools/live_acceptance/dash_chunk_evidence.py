import json
import struct

from live_acceptance import require

VIDEO_TIMESCALE = 90_000


def box_header(data, offset):
    size, kind = struct.unpack_from(">I4s", data, offset)
    require(size >= 8, f"invalid FFmpeg box size {size} for {kind!r}")
    return size, kind


def child_box(data, kind):
    offset = 0
    while offset + 8 <= len(data):
        size, child = box_header(data, offset)
        require(offset + size <= len(data), f"truncated FFmpeg box {child!r}")
        if child == kind:
            return data[offset + 8:offset + size]
        offset += size
    require(False, f"missing FFmpeg box {kind!r}")


def fragment_time(moof):
    tfdt = child_box(child_box(moof, b"traf"), b"tfdt")
    require(len(tfdt) in (8, 12) and (tfdt[0], len(tfdt)) in ((0, 8), (1, 12)),
            "invalid FFmpeg fragment decode time")
    return int.from_bytes(tfdt[4:], "big")


class ChunkRecorder:
    def __init__(self, chunks):
        self.chunks = chunks
        self.pending = bytearray()
        self.offset = 0
        self.moof = None

    def delivered(self, piece, sent_ns):
        self.pending.extend(piece)
        while len(self.pending) >= 8:
            size, kind = box_header(self.pending, 0)
            if len(self.pending) < size:
                break
            if kind == b"moof":
                require(self.moof is None, "FFmpeg fragment has no media data")
                self.moof = (self.offset, fragment_time(self.pending[8:size]))
            elif kind == b"mdat":
                require(self.moof is not None, "FFmpeg media data has no fragment header")
                start, ticks = self.moof
                self.chunks.append({"byte_start": start, "byte_end": self.offset + size,
                                    "decode_ticks": ticks, "sent_ns": sent_ns})
                self.moof = None
            self.offset += size
            del self.pending[:size]

    def finish(self):
        require(not self.pending and self.moof is None, "truncated FFmpeg chunk")


def check_presentation(deliveries, frames, segment, expected_chunks, frames_per_chunk, fps,
                       report):
    presented = {record["frame"]: record["presentation_ns"] for record in frames}
    minimum_spacing_ns = frames_per_chunk * 1_000_000_000 // (2 * fps)
    responses = []
    failures = []
    for delivery in deliveries:
        if delivery["segment"] != segment:
            continue
        end = delivery.get("completion_ns")
        chunks = []
        if "error" in delivery:
            failures.append(f"{segment}: {delivery['error']}")
        for index, chunk in enumerate(delivery["chunks"], start=1):
            ticks = chunk["decode_ticks"]
            frame, remainder = divmod(ticks * fps, VIDEO_TIMESCALE)
            observed = presented.get(frame)
            chunks.append({**chunk, "chunk": index, "frame": frame,
                           "media_us": ticks * 1_000_000 // VIDEO_TIMESCALE,
                           "presentation_ns": observed})
            if remainder or (index > 1 and frame != chunks[-2]["frame"] + frames_per_chunk):
                failures.append(f"{segment} chunk {index} has unexpected media time")
            if index > 1 and chunk["sent_ns"] - chunks[-2]["sent_ns"] < minimum_spacing_ns:
                failures.append(f"{segment} chunk {index} was delivered without pacing")
            if observed is None:
                failures.append(f"{segment} chunk {index} first frame {frame} was not presented")
            elif end is None or not chunk["sent_ns"] <= observed < end:
                failures.append(f"{segment} chunk {index} frame {frame} was outside its "
                                f"delivery window ({chunk['sent_ns']}, {observed}, {end})")
        if len(chunks) != expected_chunks:
            failures.append(f"{segment} delivered {len(chunks)} of {expected_chunks} chunks")
        if not delivery["in_progress"] or end is None:
            failures.append(f"{segment} did not complete a paced response")
        elif chunks and end <= chunks[-1]["sent_ns"]:
            failures.append(f"{segment} has no interval after its terminal chunk")
        responses.append({**delivery, "chunks": chunks})
    if len(responses) != 1:
        failures.append(f"expected one request for {segment}, got {len(responses)}")
    report.write_text(json.dumps({"segment": segment, "responses": responses,
                                  "failures": failures}, indent=2) + "\n", encoding="utf-8")
    require(not failures, "; ".join(failures))
