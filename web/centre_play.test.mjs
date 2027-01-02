import assert from "node:assert/strict";
import test from "node:test";

import { CentrePlay, centrePlaySizes } from "./centre_play.mjs";

const WIDE = { width: 960, tv: false, edge: false };

test("the button follows the width of the player", () => {
  assert.deepEqual(centrePlaySizes("bare", WIDE), { box: 72, icon: 72, top: "50%" });
  assert.deepEqual(centrePlaySizes("disc", WIDE), { box: 72, icon: 36, top: "50%" });
  assert.deepEqual(centrePlaySizes("bare", { ...WIDE, edge: true }), { box: 72, icon: 60, top: "50%" });
  assert.deepEqual(centrePlaySizes("bare", { ...WIDE, width: 619 }), { box: 56, icon: 54, top: "50%" });
  assert.deepEqual(centrePlaySizes("glass", { ...WIDE, width: 479 }), { box: 56, icon: 28, top: "41%" });
  assert.equal(centrePlaySizes("bare", { ...WIDE, width: 339 }).box, 0);
  assert.equal(centrePlaySizes("disc", { ...WIDE, width: 239 }).box, 0);
  assert.deepEqual(centrePlaySizes("bare", { ...WIDE, width: 330, upright: true }), { box: 72, icon: 72, top: "50%" });
  assert.deepEqual(centrePlaySizes("disc", { ...WIDE, width: 500, upright: true }), { box: 72, icon: 36, top: "50%" });
  assert.deepEqual(centrePlaySizes("disc", { width: 1920, tv: true, edge: false }), { box: 108, icon: 54, top: "50%" });
});

function fakeDocument() {
  return {
    createElement: () => ({
      attributes: new Map(), dataset: {}, listeners: new Map(), hidden: false, children: [],
      style: { values: new Map(), setProperty(name, value) { this.values.set(name, value); } },
      setAttribute(name, value) { this.attributes.set(name, value); },
      toggleAttribute(name, on) { if (on) this.attributes.set(name, ""); else this.attributes.delete(name); },
      append(...nodes) { this.children.push(...nodes); },
      addEventListener(type, listener) { this.listeners.set(type, listener); },
    }),
  };
}

const PAUSED = { phase: "paused", spinner: false, ad: { active: false }, pip: { suspended: false } };
const PLAY = { visible: true, enabled: true, icon_token: "icon.play" };

test("the button shows only over a picture that a press can play", () => {
  const button = new CentrePlay({ document: fakeDocument(), setIcon: () => {}, toggle: () => true });
  const shown = (changes) => {
    button.render({ kind: "disc", control: PLAY, modes: PAUSED, covered: false, player: WIDE, ...changes });
    return !button.node.hidden;
  };
  assert.equal(shown({}), true);
  assert.equal(shown({ modes: { ...PAUSED, phase: "idle" } }), true);
  assert.equal(button.node.attributes.has("data-playing"), false);
  assert.equal(shown({ control: { ...PLAY, icon_token: "icon.pause" } }), true);
  assert.equal(button.node.attributes.has("data-playing"), true);
  for (const changes of [
    { kind: undefined }, { covered: true }, { control: undefined }, { control: { ...PLAY, enabled: false } },
    { modes: undefined }, { kind: "bare", modes: { ...PAUSED, spinner: true } },
    { kind: "bare", modes: { ...PAUSED, phase: "loading" } }, { modes: { ...PAUSED, phase: "ended" } },
    { modes: { ...PAUSED, ad: { active: true } } }, { modes: { ...PAUSED, pip: { suspended: true } } },
    { player: { ...WIDE, width: 300 } },
  ]) {
    assert.equal(shown(changes), false, JSON.stringify(changes));
  }
});

test("a disc stays where it is while the ring takes the place of its drawing", () => {
  const button = new CentrePlay({ document: fakeDocument(), setIcon: () => {}, toggle: () => true });
  const render = (modes, kind = "disc") => {
    button.render({ kind, control: PLAY, modes, covered: false, player: WIDE });
    return { shown: !button.node.hidden, loading: button.node.attributes.has("data-loading") };
  };
  assert.deepEqual(render(PAUSED), { shown: true, loading: false });
  assert.deepEqual(render({ ...PAUSED, phase: "loading" }), { shown: true, loading: false });
  assert.deepEqual(render({ ...PAUSED, phase: "loading", spinner: true }), { shown: true, loading: true });
  assert.equal(button.node.style.values.get("--centre-play-size"), "72px");
  assert.deepEqual(render({ ...PAUSED, phase: "buffering", spinner: true }, "glass"), { shown: true, loading: true });
  assert.deepEqual(render({ ...PAUSED, phase: "error", spinner: true }), { shown: false, loading: false });
  assert.deepEqual(render({ ...PAUSED, spinner: true }, "bare"), { shown: false, loading: false });
  assert.deepEqual(render(PAUSED), { shown: true, loading: false });
});

test("a press that toggles playback does not reach the picture", () => {
  let handled = true;
  const button = new CentrePlay({ document: fakeDocument(), setIcon: () => {}, toggle: () => handled });
  const press = () => {
    let stopped = false;
    button.node.listeners.get("click")({ stopPropagation: () => { stopped = true; } });
    return stopped;
  };
  assert.equal(press(), true);
  handled = false;
  assert.equal(press(), false);
});
