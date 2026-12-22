import assert from "node:assert/strict";
import { test } from "node:test";

import { bridgeImaAds, imaClientSideBreaks } from "./lux_ima_ads.mjs";

function createAds(cuePoints = []) {
  const target = new EventTarget();
  return {
    cuePoints,
    completed: 0,
    addEventListener: (type, listener) => target.addEventListener(type, listener),
    removeEventListener: (type, listener) => target.removeEventListener(type, listener),
    contentComplete() { this.completed += 1; },
    emit(type, detail = {}) { target.dispatchEvent(new CustomEvent(type, { detail: { type, ...detail } })); },
  };
}

function createPlayer({ accept = true } = {}) {
  const target = new EventTarget();
  const player = {
    currentTime: 0,
    paused: true,
    ended: false,
    calls: [],
    play() { player.calls.push(["play"]); player.paused = false; return Promise.resolve(); },
    pause() { player.calls.push(["pause"]); player.paused = true; },
    setClientSideAdBreaks(breaks) { player.calls.push(["set", breaks]); return accept; },
    reportClientSideAdBreak(id, time) { player.calls.push(["report", id, time]); return true; },
    endClientSideAdBreak() { player.calls.push(["end"]); },
    addEventListener: (type, listener) => target.addEventListener(type, listener),
    removeEventListener: (type, listener) => target.removeEventListener(type, listener),
    emit: (type) => target.dispatchEvent(new Event(type)),
  };
  return player;
}

function callsOf(player, name) {
  return player.calls.filter((call) => call[0] === name);
}

test("cue points become client-side breaks in content order with the post-roll at infinity", () => {
  assert.deepEqual(imaClientSideBreaks([-1, 120, 0, 60.5]), [
    { id: "ima-cue-2", contentStart: 0 },
    { id: "ima-cue-3", contentStart: 60.5 },
    { id: "ima-cue-1", contentStart: 120 },
    { id: "ima-cue-0", contentStart: Number.POSITIVE_INFINITY },
  ]);
});

test("duplicate and invalid cue points are dropped", () => {
  assert.deepEqual(imaClientSideBreaks([0, 0, Number.NaN, "x", 30]), [
    { id: "ima-cue-0", contentStart: 0 },
    { id: "ima-cue-4", contentStart: 30 },
  ]);
  assert.deepEqual(imaClientSideBreaks([]), []);
});

test("cue points already known are published when the bridge attaches", () => {
  const player = createPlayer();
  const bridge = bridgeImaAds({ ads: createAds([0, -1]), player });
  assert.deepEqual(callsOf(player, "set"), [["set", [
    { id: "ima-cue-0", contentStart: 0 },
    { id: "ima-cue-1", contentStart: Number.POSITIVE_INFINITY },
  ]]]);
  assert.equal(bridge.breaks.length, 2);
});

test("a loaded ads manager publishes its cue points", () => {
  const ads = createAds();
  const player = createPlayer();
  bridgeImaAds({ ads, player });
  assert.equal(player.calls.length, 0);
  ads.emit("adsloaded", { cuePoints: [0, 30] });
  assert.deepEqual(callsOf(player, "set")[0][1].map((entry) => entry.id), ["ima-cue-0", "ima-cue-1"]);
});

test("a pre-roll reports the break, follows progress and resumes content", () => {
  const ads = createAds();
  const player = createPlayer();
  const bridge = bridgeImaAds({ ads, player });
  ads.emit("adsloaded", { cuePoints: [0, 30] });
  ads.emit("adbreakstart", { breakId: "ima-break-1" });
  assert.equal(bridge.activeBreakId, "ima-cue-0");
  assert.deepEqual(callsOf(player, "report"), [["report", "ima-cue-0", 0]]);
  assert.equal(callsOf(player, "pause").length, 0);
  ads.emit("adprogress", { currentTime: 4.5 });
  assert.deepEqual(callsOf(player, "report")[1], ["report", "ima-cue-0", 4.5]);
  ads.emit("adbreakend", { breakId: "ima-break-1" });
  assert.equal(bridge.activeBreakId, "");
  assert.equal(callsOf(player, "end").length, 1);
  assert.equal(callsOf(player, "play").length, 1);
});

test("a mid-roll pauses playing content and resumes it", () => {
  const ads = createAds();
  const player = createPlayer();
  bridgeImaAds({ ads, player });
  ads.emit("adsloaded", { cuePoints: [0, 30] });
  player.paused = false;
  player.currentTime = 30.4;
  ads.emit("adbreakstart", {});
  assert.deepEqual(callsOf(player, "pause").length, 1);
  assert.deepEqual(callsOf(player, "report"), [["report", "ima-cue-1", 0]]);
  ads.emit("adbreakend", {});
  assert.equal(callsOf(player, "play").length, 1);
});

test("a mid-roll over paused content leaves the content paused", () => {
  const ads = createAds();
  const player = createPlayer();
  bridgeImaAds({ ads, player });
  ads.emit("adsloaded", { cuePoints: [0, 30] });
  player.currentTime = 30;
  ads.emit("adbreakstart", {});
  ads.emit("adbreakend", {});
  assert.equal(callsOf(player, "pause").length, 0);
  assert.equal(callsOf(player, "play").length, 0);
});

test("resumeAfterBreak false leaves content paused", () => {
  const ads = createAds();
  const player = createPlayer();
  bridgeImaAds({ ads, player, resumeAfterBreak: false });
  ads.emit("adsloaded", { cuePoints: [0] });
  ads.emit("adbreakstart", {});
  ads.emit("adbreakend", {});
  assert.equal(callsOf(player, "play").length, 0);
});

test("a break is played once and the nearest unplayed cue wins", () => {
  const ads = createAds();
  const player = createPlayer();
  bridgeImaAds({ ads, player });
  ads.emit("adsloaded", { cuePoints: [10, 12] });
  player.currentTime = 11.5;
  ads.emit("adbreakstart", {});
  ads.emit("adbreakend", {});
  ads.emit("adbreakstart", {});
  assert.deepEqual(callsOf(player, "report").map((call) => call[1]), ["ima-cue-1", "ima-cue-0"]);
});

test("content ending completes the ad loader and selects the post-roll", () => {
  const ads = createAds();
  const player = createPlayer();
  bridgeImaAds({ ads, player });
  ads.emit("adsloaded", { cuePoints: [0, -1] });
  player.currentTime = 90;
  player.ended = true;
  player.emit("ended");
  player.emit("ended");
  assert.equal(ads.completed, 1);
  ads.emit("adbreakstart", {});
  assert.deepEqual(callsOf(player, "report"), [["report", "ima-cue-1", 0]]);
  ads.emit("adbreakend", {});
  assert.equal(callsOf(player, "play").length, 0);
});

test("a break far from every cue is added to the table", () => {
  const ads = createAds();
  const player = createPlayer();
  const bridge = bridgeImaAds({ ads, player, toleranceSeconds: 1 });
  ads.emit("adsloaded", { cuePoints: [0, 100] });
  player.currentTime = 50;
  ads.emit("adbreakstart", {});
  assert.deepEqual(bridge.breaks.map((entry) => entry.id), ["ima-cue-0", "ima-extra-1", "ima-cue-1"]);
  assert.deepEqual(callsOf(player, "report"), [["report", "ima-extra-1", 0]]);
});

test("a table the player rejects still reports the nearest cue", () => {
  const ads = createAds();
  const player = createPlayer({ accept: false });
  bridgeImaAds({ ads, player, toleranceSeconds: 1 });
  ads.emit("adsloaded", { cuePoints: [0, 100] });
  player.currentTime = 50;
  ads.emit("adbreakstart", {});
  assert.equal(callsOf(player, "report").length, 1);
});

test("a break start without any cue is ignored when the table cannot grow", () => {
  const ads = createAds();
  const player = createPlayer({ accept: false });
  const bridge = bridgeImaAds({ ads, player });
  ads.emit("adbreakstart", {});
  assert.equal(bridge.activeBreakId, "");
  assert.equal(callsOf(player, "report").length, 0);
  ads.emit("adbreakend", {});
  assert.equal(callsOf(player, "end").length, 0);
});

test("loading a new source clears the played breaks", () => {
  const ads = createAds();
  const player = createPlayer();
  const bridge = bridgeImaAds({ ads, player });
  ads.emit("adsloaded", { cuePoints: [0] });
  ads.emit("adbreakstart", {});
  ads.emit("adbreakend", {});
  player.emit("emptied");
  assert.deepEqual(bridge.breaks, []);
  ads.emit("adsloaded", { cuePoints: [0] });
  ads.emit("adbreakstart", {});
  assert.equal(callsOf(player, "report").length, 2);
});

test("destroy removes every listener and ends an active break once", () => {
  const ads = createAds();
  const player = createPlayer();
  const bridge = bridgeImaAds({ ads, player });
  ads.emit("adsloaded", { cuePoints: [0] });
  ads.emit("adbreakstart", {});
  bridge.destroy();
  bridge.destroy();
  assert.equal(callsOf(player, "end").length, 1);
  const before = player.calls.length;
  ads.emit("adsloaded", { cuePoints: [5] });
  ads.emit("adbreakstart", {});
  ads.emit("adprogress", { currentTime: 1 });
  player.emit("ended");
  assert.equal(player.calls.length, before);
  assert.equal(ads.completed, 0);
});
