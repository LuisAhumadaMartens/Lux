import assert from "node:assert/strict";
import { deflateSync } from "node:zlib";
import { test } from "node:test";

import { decodePng } from "./png-pixels.mjs";

const signature = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

function chunk(type, body) {
  const head = Buffer.alloc(8);
  head.writeUInt32BE(body.length, 0);
  head.write(type, 4, "latin1");
  return Buffer.concat([head, body, Buffer.alloc(4)]);
}

function image(width, height, colourType, filtered) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0);
  header.writeUInt32BE(height, 4);
  header[8] = 8;
  header[9] = colourType;
  return Buffer.concat([signature, chunk("IHDR", header), chunk("IDAT", deflateSync(Buffer.from(filtered))), chunk("IEND", Buffer.alloc(0))]);
}

test("an unfiltered RGB image returns its pixels", () => {
  const png = decodePng(image(2, 1, 2, [0, 10, 20, 30, 40, 50, 60]));
  assert.deepEqual([png.width, png.height], [2, 1]);
  assert.deepEqual(png.pixel(0, 0), [10, 20, 30]);
  assert.deepEqual(png.pixel(1, 0), [40, 50, 60]);
});

test("every row filter is undone", () => {
  const rows = [
    [0, 10, 20, 30, 40, 50, 60],
    [1, 5, 5, 5, 1, 1, 1],
    [2, 1, 2, 3, 4, 5, 6],
    [3, 2, 2, 2, 2, 2, 2],
    [4, 1, 1, 1, 1, 1, 1],
  ];
  const png = decodePng(image(2, 5, 2, rows.flat()));
  assert.deepEqual(png.pixel(0, 1), [5, 5, 5]);
  assert.deepEqual(png.pixel(1, 1), [6, 6, 6]);
  assert.deepEqual(png.pixel(0, 2), [6, 7, 8]);
  assert.deepEqual(png.pixel(1, 2), [10, 11, 12]);
  assert.deepEqual(png.pixel(0, 3), [5, 5, 6]);
  assert.deepEqual(png.pixel(1, 3), [9, 10, 11]);
  assert.deepEqual(png.pixel(0, 4), [6, 6, 7]);
  assert.deepEqual(png.pixel(1, 4), [10, 11, 12]);
});

test("an RGBA image drops its alpha channel", () => {
  const png = decodePng(image(1, 1, 6, [0, 1, 2, 3, 255]));
  assert.deepEqual(png.pixel(0, 0), [1, 2, 3]);
});

test("a pixel outside the image and unsupported input are refused", () => {
  const png = decodePng(image(1, 1, 2, [0, 1, 2, 3]));
  assert.throws(() => png.pixel(1, 0), RangeError);
  assert.throws(() => png.pixel(0, -1), RangeError);
  assert.throws(() => decodePng(Buffer.from("not a png")), /Not a PNG/);
  assert.throws(() => decodePng(signature), /Truncated/);
  assert.throws(() => decodePng(image(1, 1, 2, [9, 1, 2, 3])), /filter 9/);
  assert.throws(() => decodePng(image(1, 1, 3, [0, 1])), /Only 8-bit/);
});
