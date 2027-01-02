import assert from "node:assert/strict";
import test from "node:test";

import { AdSound, splitLabel } from "./ad_sound.mjs";

test("the label opens where its two forms differ", () => {
  assert.deepEqual(splitLabel("Ad 1 of 2", "Ad 1/2"), { head: "Ad 1", long: " of ", short: "/", tail: "2" });
  assert.deepEqual(splitLabel("Anuncio 1 de 2", "Anuncio 1/2"), { head: "Anuncio 1", long: " de ", short: "/", tail: "2" });
  assert.deepEqual(splitLabel("Anunci 11 de 12", "Anunci 11/12"), { head: "Anunci 11", long: " de ", short: "/", tail: "12" });
});

test("a label without a common start and end changes without a movement", () => {
  for (const [long, short] of [["Ad 1", "Ad 1"], ["Ad 1 of 2", "1/2"], ["Ad 1 of 2", "Ad 1"], ["", ""]]) {
    assert.equal(splitLabel(long, short), null, `${long}, ${short}`);
  }
});

test("a sound that never started has nothing to cancel", () => {
  const sound = new AdSound();
  assert.deepEqual([sound.active, sound.node], [false, null]);
  sound.cancel();
  assert.deepEqual([sound.active, sound.node], [false, null]);
});
