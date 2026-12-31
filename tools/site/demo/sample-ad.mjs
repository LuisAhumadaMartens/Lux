import { LuxUiEffect } from "lux/ui-binding";

export const sampleAdClips = Object.freeze([
  Object.freeze({ url: "https://media.lux.cat/samples/chile/master.m3u8", seconds: 10 }),
  Object.freeze({ url: "https://media.lux.cat/samples/golden-gate/master.m3u8", seconds: 10 }),
]);
export const sampleAdSkipSeconds = 5;
export const sampleAdLink = "https://lux.cat/";

const tickMilliseconds = 200;
const stallMilliseconds = 20000;
const videoStyle = "position:absolute;inset:0;width:100%;height:100%;object-fit:contain;background:black";
const playerSettings = Object.freeze([
  ["engine.output_path", "mse"],
  ["abr.max_height", 720],
  ["buffer.forward_goal_ms", 12000],
]);

export function createSampleAd({
  element,
  createPlayer,
  clips = sampleAdClips,
  openLink,
  onEnd = () => {},
}) {
  const document = element.ownerDocument;
  let current = null;

  function report(type, fields = {}) {
    element.reportAdEvent({ type, ...fields });
  }

  function applySound(run) {
    run.video.muted = run.content.muted;
    run.player.muted = run.content.muted;
    run.player.volume = run.content.volume;
  }

  function setPaused(run, paused) {
    if (run.paused !== paused) {
      run.paused = paused;
      run.idle = 0;
      report(paused ? "adpause" : "adresume");
    }
  }

  function play(run) {
    run.player.play().catch((error) => {
      if (current !== run || error?.name !== "NotAllowedError") {
        return;
      }
      run.content.muted = true;
      run.startMuted = true;
      applySound(run);
      run.player.play().catch(() => {
        if (current === run) {
          setPaused(run, true);
        }
      });
    });
  }

  function startAd(run) {
    const clip = run.clips[run.index];
    Object.assign(run, { position: 0, ready: false, offered: false, paused: false, idle: 0 });
    report("adstart", {
      podPosition: run.index,
      podSize: run.clips.length,
      duration: clip.seconds,
      skipOffset: run.choices.skip ? sampleAdSkipSeconds : Number.NaN,
      skippable: false,
      clickThrough: run.choices.link,
    });
    run.player.src = clip.url;
    applySound(run);
    play(run);
  }

  function advance(run) {
    run.index += 1;
    if (run.index < run.clips.length) {
      startAd(run);
    } else {
      finish({ reason: "complete", resume: true });
    }
  }

  function tick(run) {
    const clip = run.clips[run.index];
    const time = run.ready ? run.player.currentTime : 0;
    if (time > run.position) {
      run.position = time;
      run.idle = 0;
      report("adprogress", { currentTime: Math.min(time, clip.seconds), duration: clip.seconds });
    } else if (!run.paused) {
      run.idle += tickMilliseconds;
    }
    if (run.choices.skip && !run.offered && time >= sampleAdSkipSeconds) {
      run.offered = true;
      report("adskippablestatechange", { skippable: true });
    }
    if (time >= clip.seconds || (run.ready && run.player.ended)) {
      advance(run);
    } else if (run.idle >= stallMilliseconds) {
      finish({ reason: "failed", resume: true });
    }
  }

  function onEffect(event) {
    const run = current;
    const kind = event.detail?.kind;
    if (kind === LuxUiEffect.AD_PAUSE) {
      setPaused(run, true);
      run.player.pause();
    } else if (kind === LuxUiEffect.AD_RESUME) {
      setPaused(run, false);
      play(run);
    } else if (kind === LuxUiEffect.SKIP_AD && run.offered) {
      advance(run);
    } else if (kind === LuxUiEffect.AD_CLICK_THROUGH && run.choices.link) {
      setPaused(run, true);
      run.player.pause();
      openLink(sampleAdLink);
    }
  }

  function onContentPlay() {
    current.content.pause();
  }

  function onContentVolume() {
    applySound(current);
  }

  const listeners = [["uieffect", onEffect], ["play", onContentPlay], ["volumechange", onContentVolume]];

  function finish({ reason, resume }) {
    const run = current;
    if (run === null) {
      return;
    }
    current = null;
    clearInterval(run.timer);
    for (const [type, listener] of listeners) {
      element.removeEventListener(type, listener);
    }
    report("adbreakend");
    run.player.dispose();
    run.video.remove();
    if (run.content.muted === run.startMuted && run.content.volume === run.startVolume) {
      run.content.muted = run.mutedBefore;
    }
    if (resume && run.wasPlaying) {
      run.content.play().catch(() => {});
    }
    onEnd(reason);
  }

  function start(content, choices) {
    if (current !== null) {
      return false;
    }
    const video = document.createElement("video");
    video.setAttribute("playsinline", "");
    video.setAttribute("data-sample-ad", "");
    video.style.cssText = videoStyle;
    element.adContainer.append(video);
    video.load();
    let player;
    try {
      player = createPlayer(video);
      for (const [key, value] of playerSettings) {
        player.setSetting(key, value);
      }
    } catch (error) {
      player?.dispose();
      video.remove();
      throw error;
    }
    const wasPlaying = content.paused === false && content.ended !== true;
    if (wasPlaying) {
      content.pause();
    }
    const run = {
      content,
      choices,
      player,
      video,
      wasPlaying,
      mutedBefore: content.muted,
      startMuted: choices.muted,
      startVolume: content.volume,
      clips: clips.slice(0, choices.count),
      index: 0,
    };
    current = run;
    content.muted = choices.muted;
    for (const [type, listener] of listeners) {
      element.addEventListener(type, listener);
    }
    player.addEventListener("playing", () => {
      if (current === run) {
        run.ready = true;
      }
    });
    player.addEventListener("error", () => {
      if (current === run) {
        finish({ reason: "failed", resume: true });
      }
    });
    report("adbreakstart");
    startAd(run);
    run.timer = setInterval(() => tick(run), tickMilliseconds);
    return true;
  }

  return {
    get active() {
      return current !== null;
    },
    start,
    cancel() {
      finish({ reason: "cancelled", resume: false });
    },
  };
}
