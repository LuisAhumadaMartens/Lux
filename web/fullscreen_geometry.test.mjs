import assert from "node:assert/strict";
import test from "node:test";
import { fullscreenTurnFrames, playerSpace } from "./fullscreen_geometry.mjs";

test("a clockwise turn maps viewport positions, rectangles and wheel axes into player coordinates", () => {
  const turn = playerSpace({ left: 20, top: 30, width: 390, height: 844 }, 844, 390);
  assert.deepEqual(turn.point(410, 30), { x: 0, y: 0 });
  assert.deepEqual(turn.point(20, 874), { x: 844, y: 390 });
  assert.deepEqual(turn.rect({ left: 37, top: 130, width: 12, height: 600 }), {
    x: 100, y: 361, left: 100, top: 361, width: 600, height: 12, right: 700, bottom: 373,
  });
  assert.deepEqual(turn.vector(15, -26), { x: -26, y: -15 });
});

test("a point and a control rect keep their local geometry during the grow and turn", () => {
  for (const angle of [0, 25, 45, 65, 90]) {
    const scale = .75;
    const sine = Math.sin(angle * Math.PI / 180);
    const cosine = Math.cos(angle * Math.PI / 180);
    const viewport = (x, y) => ({ x: 180 + scale * (cosine * x - sine * y), y: 340 + scale * (sine * x + cosine * y) });
    const boxAt = (x, y, width, height) => {
      const centre = viewport(x, y);
      const w = scale * (width * cosine + height * sine);
      const h = scale * (height * cosine + width * sine);
      return { left: centre.x - w / 2, top: centre.y - h / 2, width: w, height: h };
    };
    const turn = playerSpace(boxAt(0, 0, 800, 400), 800, 400, angle, scale);
    const point = viewport(190, 115);
    const mapped = turn.point(point.x, point.y);
    const box = turn.rect(boxAt(190, 115, 120, 20), { offsetWidth: 120, offsetHeight: 20 });
    for (const [actual, expected] of [[mapped.x, 590], [mapped.y, 315], [box.left, 530], [box.top, 305],
      [box.width, 120], [box.height, 20]]) {
      assert.ok(Math.abs(actual - expected) < 1e-9, `${angle}: ${actual} versus ${expected}`);
    }
  }
});

test("the turn animation keeps the two centres aligned and grows along the long edge", () => {
  const inline = { left: 20, top: 60, width: 320, height: 180 };
  const fullscreen = { left: 0, top: 0, width: 400, height: 800 };
  assert.deepEqual(fullscreenTurnFrames(inline, fullscreen, false, true), [
    { translate: "calc(-50% + -20px) calc(-50% + -250px)", rotate: "0deg", scale: "0.4" },
    { translate: "-50% -50%", rotate: "90deg", scale: "1" },
  ]);
  assert.deepEqual(fullscreenTurnFrames(fullscreen, inline, true, false), [
    { translate: "calc(0px + 20px) calc(0px + 250px)", rotate: "90deg", scale: "2.5" },
    { translate: "0px 0px", rotate: "0deg", scale: "1" },
  ]);
});
