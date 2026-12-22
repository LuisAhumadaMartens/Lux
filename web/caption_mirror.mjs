const MODE_SHOWING = "showing";
const MODE_DISABLED = "disabled";
const DEFAULT_INTERVAL_MS = 100;
const MICROSECONDS = 1_000_000;

const ALIGNMENTS = Object.freeze({ left: "left", centre: "center", right: "right" });
const VERTICAL_SETTINGS = new Map([["vertical_rl", "rl"], ["vertical_lr", "lr"]]);

const tracks = new WeakMap();

function cueKey(cue) {
  return `${cue.track}:${cue.id}`;
}

function escapeText(text) {
  return text.replaceAll("&", "&amp;").replaceAll("<", "&lt;").replaceAll(">", "&gt;");
}

function cueText(cue) {
  return escapeText(cue.runs.map((run) => run.text).join(""));
}

function nativeTrack(video, label, language) {
  const existing = tracks.get(video);
  if (existing !== undefined) {
    return existing;
  }
  const track = video.addTextTrack("captions", label, language);
  tracks.set(video, track);
  return track;
}

export class CaptionMirror {
  constructor(video, options = {}) {
    this.video = video;
    this.source = options.source ?? null;
    this.label = options.label ?? "Lux captions";
    this.language = options.language ?? "";
    this.intervalMs = options.intervalMs ?? DEFAULT_INTERVAL_MS;
    this.createCue = options.createCue ?? ((start, end, text) => new globalThis.VTTCue(start, end, text));
    this.setTimer = options.setTimer ?? ((callback, delay) => globalThis.setInterval(callback, delay));
    this.clearTimer = options.clearTimer ?? ((token) => globalThis.clearInterval(token));
    this.track = null;
    this.cues = new Map();
    this.timer = null;
    this.mirroredVersion = null;
    this.active = false;
    this.disposed = false;
    this.poll = () => {
      if (this.active && !this.disposed) {
        this.refresh();
      }
    };
  }

  get running() {
    return this.active;
  }

  start() {
    if (this.disposed || this.active || this.source === null) {
      return;
    }
    this.track = nativeTrack(this.video, this.label, this.language);
    this.track.mode = MODE_SHOWING;
    this.active = true;
    this.mirroredVersion = null;
    this.refresh();
    this.timer = this.setTimer(this.poll, this.intervalMs);
  }

  stop() {
    if (!this.active) {
      return;
    }
    this.active = false;
    if (this.timer !== null) {
      this.clearTimer(this.timer);
      this.timer = null;
    }
    this.clear();
    this.mirroredVersion = null;
    if (this.track !== null) {
      this.track.mode = MODE_DISABLED;
    }
  }

  refresh() {
    if (this.source === null) {
      return;
    }
    const frame = this.source.take();
    if (frame.version === this.mirroredVersion) {
      return;
    }
    const document = this.source.read();
    this.reconcile(frame.showing === 0 || document.preferences?.enabled === false ? [] : document.cues);
    this.mirroredVersion = frame.version;
  }

  reconcile(cues) {
    const keep = new Set();
    for (const cue of cues) {
      const key = cueKey(cue);
      keep.add(key);
      const start = cue.start_us / MICROSECONDS;
      const end = cue.end_us / MICROSECONDS;
      const text = cueText(cue);
      const existing = this.cues.get(key);
      if (existing === undefined) {
        const created = this.createCue(start, end, text);
        created.id = key;
        this.style(created, cue);
        this.track.addCue(created);
        this.cues.set(key, created);
        continue;
      }
      if (existing.startTime !== start) {
        existing.startTime = start;
      }
      if (existing.endTime !== end) {
        existing.endTime = end;
      }
      if (existing.text !== text) {
        existing.text = text;
      }
      this.style(existing, cue);
    }
    for (const [key, native] of this.cues) {
      if (!keep.has(key)) {
        this.track.removeCue(native);
        this.cues.delete(key);
      }
    }
  }

  style(native, cue) {
    const align = ALIGNMENTS[cue.text_align] ?? "center";
    if (native.align !== align) {
      native.align = align;
    }
    const vertical = VERTICAL_SETTINGS.get(cue.writing_mode) ?? "";
    if (native.vertical !== vertical) {
      native.vertical = vertical;
    }
  }

  clear() {
    if (this.track !== null) {
      for (const native of this.cues.values()) {
        this.track.removeCue(native);
      }
    }
    this.cues.clear();
  }

  dispose() {
    if (this.disposed) {
      return;
    }
    this.stop();
    this.disposed = true;
    this.source = null;
  }
}
