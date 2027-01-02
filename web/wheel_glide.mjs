const DECAY_GAP_MS = 120;
const HISTORY_LIMIT = 512;

function tailStart(history) {
  const count = history.length;
  if (count < 12) {
    return -1;
  }
  const gaps = history.slice(1).map((sample, index) => sample.time - history[index].time)
    .filter((gap) => gap > 0).sort((a, b) => a - b);
  const median = Math.max(4, gaps[Math.floor(gaps.length / 2)] || 8);
  const speeds = history.map(({ delta, time }, index) => Math.abs(delta)
    / (index === 0 ? 1 : Math.min(Math.max(Math.round((time - history[index - 1].time) / median), 1), 4)));
  const smoothed = speeds.map((_, index) => {
    const window = speeds.slice(Math.max(0, index - 2), index + 3);
    return window.reduce((sum, speed) => sum + speed, 0) / window.length;
  });
  const last = history[count - 1];
  let start = count - 1;
  let peak = smoothed[start];
  while (start > 0 && history[start].time - history[start - 1].time < DECAY_GAP_MS
    && Math.sign(history[start - 1].delta) === Math.sign(last.delta) && smoothed[start - 1] >= peak * 0.97 - 0.22) {
    start -= 1;
    peak = Math.max(peak, smoothed[start]);
  }
  while (start < count - 2 && smoothed[start + 1] >= smoothed[start] * 0.99) {
    start += 1;
  }
  const duration = last.time - history[start].time;
  const speedAt = (fraction) => smoothed[history.findIndex(({ time }) => time >= history[start].time + duration * fraction)];
  return duration >= 300 && smoothed[start] >= 1.5
    && speedAt(0.5) <= smoothed[start] * 0.4 && speedAt(0.25) <= smoothed[start] * 0.72 ? start : -1;
}

export function gliding(wheel, delta) {
  const speed = Math.abs(delta);
  const lastSpeed = Math.abs(wheel.lastDelta);
  wheel.lastDelta = delta || wheel.lastDelta;
  if (!lastSpeed || speed < 0.5) {
    wheel.decay = [];
    return wheel.gliding;
  }
  const ratio = speed / lastSpeed;
  if (ratio > 1.12 && speed > 1.5) {
    wheel.decay = [];
    wheel.gliding = false;
    return false;
  }
  if (wheel.gliding) {
    return true;
  }
  if (ratio > 0.72 && ratio < 0.995) {
    wheel.decay.push({ ratio, x: wheel.x });
  } else {
    wheel.decay = [];
  }
  if (wheel.decay.length >= 7) {
    const average = wheel.decay.reduce((sum, sample) => sum + sample.ratio, 0) / wheel.decay.length;
    if (wheel.decay.every((sample) => Math.abs(sample.ratio - average) < 0.07)) {
      wheel.gliding = true;
      wheel.x = wheel.decay[0].x;
    }
  }
  if (wheel.decay.length > 12) {
    wheel.decay.shift();
  }
  return wheel.gliding;
}

export function resetWheelGlide(wheel) {
  wheel.decay = [];
  wheel.lastDelta = 0;
  wheel.gliding = false;
  wheel.history = [];
}

export function trackWheelGlide(wheel, delta, time) {
  const gap = time - wheel.time;
  wheel.time = time;
  if (gap >= DECAY_GAP_MS || delta * wheel.lastDelta < 0) {
    resetWheelGlide(wheel);
  }
  if (delta !== 0) {
    wheel.history.push({ time, delta, x: wheel.x });
    if (wheel.history.length > HISTORY_LIMIT) {
      wheel.history.shift();
    }
  }
  return gliding(wheel, delta);
}

export function wheelLift(wheel) {
  const start = tailStart(wheel.history);
  return start < 0 ? null : wheel.history[start].x;
}
