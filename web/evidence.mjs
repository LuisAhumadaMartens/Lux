import {
  frameStampMinimumSize,
  readQuarterStamp,
  unpackFrameStamp,
} from "./frame_stamp.mjs";

export const evidenceSchema = 1;
export const evidenceProducer = "web";
export const evidenceBound = 4096;
export const evidenceMediaEvents = Object.freeze([
  "loadstart",
  "durationchange",
  "loadedmetadata",
  "loadeddata",
  "canplay",
  "canplaythrough",
  "play",
  "playing",
  "pause",
  "waiting",
  "seeked",
  "ended",
  "emptied",
  "stalled",
  "suspend",
  "ratechange",
  "timeupdate",
  "error",
]);

const recordFields = Object.freeze({
  video_presented: [
    "track",
    "pts_us",
    "clock_us",
    "duration_us",
    "stream",
    "frame",
    "presented_frames",
  ],
  media_event: ["event", "current_time_us"],
  seek: ["mode", "target_us", "resolved_us"],
  lost: ["count"],
});

const quarterSize = 128;
const staleFrameToleranceUs = 1000;
const maximumTicketStarts = 8;
const nanosecondsPerMillisecond = 1e6;
const microsecondsPerSecond = 1e6;

export function formatEvidenceHeader(producer = evidenceProducer) {
  return JSON.stringify({ schema: evidenceSchema, kind: "header", producer });
}

export function formatEvidenceRecord(record) {
  const fields = recordFields[record.kind];
  if (fields === undefined) {
    throw new RangeError(`The web producer does not write ${record.kind} records`);
  }
  const line = { t: record.t, kind: record.kind };
  if (record.ticket !== undefined && record.ticket !== 0) {
    line.ticket = record.ticket;
  }
  for (const name of fields) {
    const value = record[name];
    if (value !== undefined && value !== null) {
      line[name] = value;
    }
  }
  return JSON.stringify(line);
}

function microseconds(seconds) {
  return Math.round(seconds * microsecondsPerSecond);
}

function nanoseconds(milliseconds) {
  return Math.max(0, Math.round(milliseconds * nanosecondsPerMillisecond));
}

function isDocumentTime(milliseconds) {
  return Number.isFinite(milliseconds) && milliseconds >= 0;
}

export const staleFrame = Object.freeze({ stale: true });

function captureVideoFrame(video) {
  return typeof VideoFrame === "function" ? new VideoFrame(video) : null;
}

function shownFramePts(video) {
  let frame = null;
  try {
    frame = captureVideoFrame(video);
    return frame === null ? null : frame.timestamp;
  } catch {
    return null;
  } finally {
    frame?.close();
  }
}

function sameFrame(ptsUs, otherPtsUs) {
  return ptsUs !== null && otherPtsUs !== null && Math.abs(ptsUs - otherPtsUs) <= staleFrameToleranceUs;
}

export function createCanvasStampReader(options = {}) {
  const size = options.size ?? quarterSize;
  const captureFrame = options.captureFrame ?? captureVideoFrame;
  const createCanvas =
    options.createCanvas ??
    (() =>
      typeof OffscreenCanvas === "function"
        ? new OffscreenCanvas(size, size)
        : Object.assign(document.createElement("canvas"), { width: size, height: size }));
  let context = null;
  let luma = null;
  return function readStamp(video, metadata) {
    const width = video.videoWidth;
    const height = video.videoHeight;
    if (width < frameStampMinimumSize || height < frameStampMinimumSize) {
      return null;
    }
    if (context === null) {
      context = createCanvas().getContext("2d", { willReadFrequently: true });
      luma = new Uint8Array(size * size);
    }
    const captured = metadata === undefined ? null : captureFrame(video);
    try {
      if (
        captured !== null &&
        Math.abs(captured.timestamp - microseconds(metadata.mediaTime)) > staleFrameToleranceUs
      ) {
        return staleFrame;
      }
      const image = options.drawVideoElement ? video : captured ?? video;
      context.drawImage(image, 0, 0, (size * width) / (width >> 1), (size * height) / (height >> 1));
    } finally {
      captured?.close();
    }
    const { data } = context.getImageData(0, 0, size, size);
    for (let index = 0; index < luma.length; index += 1) {
      const offset = index * 4;
      luma[index] = (data[offset] * 299 + data[offset + 1] * 587 + data[offset + 2] * 114) / 1000;
    }
    return readQuarterStamp({ bytes: luma, size });
  };
}

export function createEvidenceRecorder(video, options = {}) {
  const now = options.now ?? (() => performance.now());
  const bound = options.bound ?? evidenceBound;
  const readStamp = options.readStamp ?? createCanvasStampReader();
  const readFrameStamp =
    options.readFrameStamp ?? createCanvasStampReader({ captureFrame: (source) => source.frame.clone() });
  const events = options.events ?? evidenceMediaEvents;
  const readShownPts = options.readShownPts ?? shownFramePts;
  let reportedPtsUs = null;
  const probe = (globalThis.__luxProbe ??= []);
  const probeStamp = createCanvasStampReader({ drawVideoElement: true, captureFrame: () => null });
  const shownStamp = () => {
    try {
      const word = probeStamp(video);
      return word === null || word === undefined || word === staleFrame ? null : unpackFrameStamp(word)?.frame ?? null;
    } catch {
      return null;
    }
  };
  let pending = [];
  let refused = 0;
  let headerWritten = false;
  let ticket = 1;
  const ticketStarts = [];
  let stopped = false;
  let callback = null;
  let drawn = 0;

  function write(record) {
    if (pending.length >= bound) {
      refused += 1;
      return;
    }
    pending.push(formatEvidenceRecord(record));
  }

  function currentTimeUs() {
    return microseconds(video.currentTime);
  }

  function startIndexOf(presentedAt) {
    if (!isDocumentTime(presentedAt)) {
      return ticketStarts.length - 1;
    }
    for (let index = ticketStarts.length - 1; index >= 0; index -= 1) {
      if (ticketStarts[index].at <= presentedAt) {
        return index;
      }
    }
    return -1;
  }

  function ticketOf(presentedAt, ptsUs) {
    const last = startIndexOf(presentedAt);
    if (last < 0) {
      return ticketStarts.length === 0 ? ticket : ticketStarts[0].ticket - 1;
    }
    let filed = ticketStarts[last].ticket;
    let shownBefore = true;
    for (let index = last; index >= 0; index -= 1) {
      const start = ticketStarts[index];
      shownBefore = shownBefore && sameFrame(start.shownPtsUs, ptsUs);
      if (shownBefore) {
        filed = start.ticket - 1;
      }
      start.shownPtsUs = null;
    }
    return filed;
  }

  function onEvent(event) {
    if (stopped) {
      return;
    }
    const at = now();
    const t = nanoseconds(at);
    if (event.type === "seeking") {
      ticket += 1;
      const shownPtsUs = readShownPts(video);
      probe.push({ e: "seeking", at, vf: typeof VideoFrame, shown: shownPtsUs, sf: shownStamp(), reported: reportedPtsUs, ct: video.currentTime });
      ticketStarts.push({ ticket, at, shownPtsUs: sameFrame(shownPtsUs, reportedPtsUs) ? null : shownPtsUs });
      if (ticketStarts.length > maximumTicketStarts) {
        ticketStarts.shift();
      }
      write({
        t,
        kind: "seek",
        ticket,
        mode: "accurate",
        target_us: currentTimeUs(),
      });
    }
    if (event.type === "seeked" || event.type === "pause") {
      probe.push({ e: event.type, at, shown: readShownPts(video), sf: shownStamp(), reported: reportedPtsUs, ct: video.currentTime });
    }
    write({ t, kind: "media_event", event: event.type, current_time_us: currentTimeUs() });
  }

  function recordPresented({ at, presentedAt, ptsUs, word, presentedFrames }) {
    if (stopped) {
      return;
    }
    const frameTicket = ticketOf(presentedAt, ptsUs);
    reportedPtsUs = ptsUs;
    if (word === staleFrame) {
      return;
    }
    const stamp = word === null || word === undefined ? null : unpackFrameStamp(word);
    write({
      t: nanoseconds(at),
      kind: "video_presented",
      ticket: frameTicket,
      pts_us: ptsUs,
      stream: stamp?.stream,
      frame: stamp?.frame,
      presented_frames: presentedFrames,
    });
  }

  function onFrame(frameNow, metadata) {
    if (stopped) {
      return;
    }
    callback = video.requestVideoFrameCallback(onFrame);
    const entry = {
      e: "frame",
      at: now(),
      now: frameNow,
      pt: metadata.presentationTime,
      edt: metadata.expectedDisplayTime,
      pts: microseconds(metadata.mediaTime),
      count: metadata.presentedFrames,
      reported: reportedPtsUs,
    };
    probe.push(entry);
    recordPresented({
      at: isDocumentTime(metadata.expectedDisplayTime) ? metadata.expectedDisplayTime : frameNow,
      presentedAt: metadata.presentationTime,
      ptsUs: microseconds(metadata.mediaTime),
      word: readStamp(video, metadata),
      presentedFrames: metadata.presentedFrames,
    });
    entry.shown = readShownPts(video);
    entry.sf = shownStamp();
  }

  const listened = [...events, "seeking"];
  for (const name of listened) {
    video.addEventListener(name, onEvent);
  }
  if (typeof video.requestVideoFrameCallback === "function") {
    callback = video.requestVideoFrameCallback(onFrame);
  }

  return {
    recordDrawnFrame(frame, at = now()) {
      if (stopped) {
        return;
      }
      drawn += 1;
      recordPresented({
        at,
        presentedAt: at,
        ptsUs: frame.timestamp,
        word: readFrameStamp(
          { videoWidth: frame.displayWidth, videoHeight: frame.displayHeight, frame },
          { mediaTime: frame.timestamp / microsecondsPerSecond },
        ),
        presentedFrames: drawn,
      });
    },
    lines() {
      const lines = [];
      if (!headerWritten) {
        headerWritten = true;
        lines.push(formatEvidenceHeader());
      }
      lines.push(...pending);
      if (refused > 0) {
        lines.push(formatEvidenceRecord({ t: nanoseconds(now()), kind: "lost", count: refused }));
        refused = 0;
      }
      pending = [];
      return lines;
    },
    stop() {
      if (stopped) {
        return;
      }
      stopped = true;
      for (const name of listened) {
        video.removeEventListener(name, onEvent);
      }
      if (callback !== null) {
        video.cancelVideoFrameCallback(callback);
        callback = null;
      }
    },
  };
}
