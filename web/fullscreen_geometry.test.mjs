import assert from "node:assert/strict";
import test from "node:test";
import { fullscreenHostScale, fullscreenTurnFrames, playerSpace } from "./fullscreen_geometry.mjs";

test("a scale within half a percent keeps viewport coordinates", () => {
  assert.equal(playerSpace({ left: 20, top: 30, width: 640.4, height: 359.6 }, 640, 360), null);
  assert.equal(playerSpace({ left: 20, top: 30, width: 637, height: 361.7 }, 640, 360), null);
  assert.equal(playerSpace({ left: 20, top: 30, width: 398, height: 201 }, 400, 200), null);
  assert.equal(playerSpace({ left: 20, top: 30, width: 80.4, height: 44.6 }, 80, 45), null);
});

test("host scaling maps viewport points, rectangles and pixel distances into layout pixels", () => {
  for (const scale of [0.5, 0.78, 1.5]) {
    const view = playerSpace({ left: 25, top: 20, width: 640 * scale, height: 360 * scale }, 640, 360);
    const point = view.point(25 + 450 * scale, 20 + 280 * scale);
    const rect = view.rect({ left: 25 + 20 * scale, top: 20 + 320 * scale, width: 600 * scale, height: 10 * scale });
    const motion = view.vector(12 * scale, -24 * scale);
    for (const [actual, expected] of [[point.x, 450], [point.y, 280], [rect.left, 20], [rect.top, 320],
      [rect.width, 600], [rect.height, 10], [motion.x, 12], [motion.y, -24]]) {
      assert.ok(Math.abs(actual - expected) < 1e-9, `${scale}: ${actual} versus ${expected}`);
    }
    assert.deepEqual(view.vector(1, -2, false), { x: 1, y: -2 });
  }
});

test("a clockwise turn maps viewport positions, rectangles and wheel axes into player coordinates", () => {
  const turn = playerSpace({ left: 20, top: 30, width: 390, height: 844 }, 844, 390, 90);
  assert.deepEqual(turn.point(410, 30), { x: 0, y: 0 });
  assert.deepEqual(turn.point(20, 874), { x: 844, y: 390 });
  assert.deepEqual(turn.rect({ left: 37, top: 130, width: 12, height: 600 }), {
    x: 100, y: 361, left: 100, top: 361, width: 600, height: 12, right: 700, bottom: 373,
  });
  assert.deepEqual(turn.vector(15, -26), { x: -26, y: -15 });
});

test("host scaling composes with the grow and turn on both axes", () => {
  for (const angle of [0, 25, 45, 65, 90]) {
    const scale = .75;
    const hostX = .78;
    const hostY = .5;
    const sine = Math.sin(angle * Math.PI / 180);
    const cosine = Math.cos(angle * Math.PI / 180);
    const viewport = (x, y) => ({
      x: 180 + hostX * scale * (cosine * x - sine * y), y: 340 + hostY * scale * (sine * x + cosine * y),
    });
    const boxAt = (x, y, width, height) => {
      const centre = viewport(x, y);
      const w = hostX * scale * (width * cosine + height * sine);
      const h = hostY * scale * (height * cosine + width * sine);
      return { left: centre.x - w / 2, top: centre.y - h / 2, width: w, height: h };
    };
    const turn = playerSpace(boxAt(0, 0, 800, 400), 800, 400, angle, scale);
    const point = viewport(190, 115);
    const mapped = turn.point(point.x, point.y);
    const box = turn.rect(boxAt(190, 115, 120, 20), { offsetWidth: 120, offsetHeight: 20 });
    const motion = turn.vector(point.x - 180, point.y - 340);
    for (const [actual, expected] of [[mapped.x, 590], [mapped.y, 315], [box.left, 530], [box.top, 305],
      [box.width, 120], [box.height, 20], [motion.x, 190], [motion.y, 115]]) {
      assert.ok(Math.abs(actual - expected) < 1e-9, `${angle}: ${actual} versus ${expected}`);
    }
  }
});

test("the turn back into a scaled host translates in layout pixels", () => {
  const fullscreen = { left: 0, top: 0, width: 400, height: 800 };
  const inline = { left: 20, top: 60, width: 160, height: 90 };
  const scale = fullscreenHostScale(inline, 320, 180, false);
  assert.deepEqual(scale, { x: .5, y: .5 });
  assert.deepEqual(fullscreenTurnFrames(fullscreen, inline, true, false, scale), [
    { width: "1600px", height: "800px", translate: "calc(0px + -440px) calc(0px + 280px)", rotate: "90deg" },
    { width: "320px", height: "180px", translate: "0px 0px", rotate: "0deg" },
  ]);
});

test("the turn animation keeps the two centres aligned and grows along the long edge", () => {
  const inline = { left: 20, top: 60, width: 320, height: 180 };
  const fullscreen = { left: 0, top: 0, width: 400, height: 800 };
  assert.deepEqual(fullscreenTurnFrames(inline, fullscreen, false, true), [
    { width: "320px", height: "180px", translate: "calc(-50% + -20px) calc(-50% + -250px)", rotate: "0deg" },
    { width: "800px", height: "400px", translate: "-50% -50%", rotate: "90deg" },
  ]);
  assert.deepEqual(fullscreenTurnFrames(fullscreen, inline, true, false), [
    { width: "800px", height: "400px", translate: "calc(0px + -220px) calc(0px + 140px)", rotate: "90deg" },
    { width: "320px", height: "180px", translate: "0px 0px", rotate: "0deg" },
  ]);
});
