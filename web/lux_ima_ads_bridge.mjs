const DEFAULT_TOLERANCE_SECONDS = 2;
const CUE_PREFIX = "ima-cue-";
const EXTRA_PREFIX = "ima-extra-";

function finiteTime(value) {
  const time = Number(value);
  return Number.isFinite(time) && time >= 0 ? time : 0;
}

export function imaClientSideBreaks(cuePoints) {
  const breaks = [];
  const seen = new Set();
  for (let index = 0; index < cuePoints.length; index += 1) {
    const cue = cuePoints[index];
    if (typeof cue !== "number" || Number.isNaN(cue)) {
      continue;
    }
    const contentStart = cue < 0 ? Number.POSITIVE_INFINITY : cue;
    if (seen.has(contentStart)) {
      continue;
    }
    seen.add(contentStart);
    breaks.push({ id: `${CUE_PREFIX}${index}`, contentStart });
  }
  return breaks.sort((a, b) => a.contentStart - b.contentStart);
}

export function bridgeImaAds({
  ads,
  player,
  toleranceSeconds = DEFAULT_TOLERANCE_SECONDS,
  resumeAfterBreak = true,
}) {
  let table = [];
  const played = new Set();
  let active = null;
  let pausedByBridge = false;
  let extraCounter = 0;
  let contentEnded = false;
  let destroyed = false;

  const publish = (breaks) => {
    table = breaks;
    return player.setClientSideAdBreaks(table) === true;
  };

  const pickBreak = () => {
    const unplayed = table.filter((entry) => !played.has(entry.id));
    if (contentEnded || player.ended === true) {
      const post = unplayed.find((entry) => entry.contentStart === Number.POSITIVE_INFINITY);
      if (post) {
        return post;
      }
    }
    const time = finiteTime(player.currentTime);
    let best = null;
    let bestDistance = Number.POSITIVE_INFINITY;
    for (const entry of unplayed) {
      if (!Number.isFinite(entry.contentStart)) {
        continue;
      }
      const distance = Math.abs(entry.contentStart - time);
      if (distance < bestDistance) {
        best = entry;
        bestDistance = distance;
      }
    }
    if (best && bestDistance <= toleranceSeconds) {
      return best;
    }
    extraCounter += 1;
    const extra = { id: `${EXTRA_PREFIX}${extraCounter}`, contentStart: time };
    const merged = [...table, extra].sort((a, b) => a.contentStart - b.contentStart);
    return publish(merged) ? extra : best;
  };

  const onLoaded = (event) => {
    played.clear();
    active = null;
    publish(imaClientSideBreaks(event.detail.cuePoints));
  };

  const onBreakStart = () => {
    const entry = pickBreak();
    if (!entry) {
      return;
    }
    active = entry;
    played.add(entry.id);
    pausedByBridge = player.paused !== true;
    if (pausedByBridge) {
      player.pause();
    }
    player.reportClientSideAdBreak(entry.id, 0);
  };

  const onProgress = (event) => {
    if (active) {
      player.reportClientSideAdBreak(active.id, finiteTime(event.detail.currentTime));
    }
  };

  const onBreakEnd = () => {
    if (!active) {
      return;
    }
    const wasPreRoll = active.contentStart === 0;
    active = null;
    player.endClientSideAdBreak();
    if (resumeAfterBreak && (pausedByBridge || wasPreRoll) && !contentEnded && player.ended !== true) {
      Promise.resolve(player.play()).catch(() => {});
    }
    pausedByBridge = false;
  };

  const onEnded = () => {
    if (contentEnded) {
      return;
    }
    contentEnded = true;
    ads.contentComplete();
  };

  const onEmptied = () => {
    contentEnded = false;
    played.clear();
    active = null;
    table = [];
  };

  ads.addEventListener("adsloaded", onLoaded);
  ads.addEventListener("adbreakstart", onBreakStart);
  ads.addEventListener("adprogress", onProgress);
  ads.addEventListener("adbreakend", onBreakEnd);
  player.addEventListener("ended", onEnded);
  player.addEventListener("emptied", onEmptied);
  if (ads.cuePoints.length > 0) {
    publish(imaClientSideBreaks(ads.cuePoints));
  }

  return {
    get activeBreakId() {
      return active === null ? "" : active.id;
    },
    get breaks() {
      return table.map((entry) => ({ ...entry }));
    },
    destroy() {
      if (destroyed) {
        return;
      }
      destroyed = true;
      ads.removeEventListener("adsloaded", onLoaded);
      ads.removeEventListener("adbreakstart", onBreakStart);
      ads.removeEventListener("adprogress", onProgress);
      ads.removeEventListener("adbreakend", onBreakEnd);
      player.removeEventListener("ended", onEnded);
      player.removeEventListener("emptied", onEmptied);
      if (active) {
        active = null;
        player.endClientSideAdBreak();
      }
    },
  };
}
