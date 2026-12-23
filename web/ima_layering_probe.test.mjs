import assert from "node:assert/strict";
import { test } from "node:test";

import { probeAdLayering } from "./ima_layering_probe.mjs";

function rect(left, top, width, height) {
  return { left, top, width, height, right: left + width, bottom: top + height };
}

function scene(build) {
  const nodes = [];
  const root = {
    querySelectorAll: () => nodes,
    elementsFromPoint: (x, y) => [...nodes]
      .filter((node) => node.hits !== false && node.box.left <= x && x < node.box.right && node.box.top <= y && y < node.box.bottom)
      .sort((a, b) => b.layer - a.layer),
  };
  const view = { getComputedStyle: (node) => node.style };
  const make = ({
    part, box, layer = "auto", position = "absolute", display = "block", visibility = "visible", opacity = "1", parent = null, hits = true,
  }) => {
    const node = {
      part,
      box,
      layer: Number.isFinite(Number(layer)) ? Number(layer) : 0,
      hits,
      parent,
      order: nodes.length,
      style: { zIndex: String(layer), position, display, visibility, opacity },
      getAttribute: (name) => (name === "part" ? part : null),
      localName: "div",
      getBoundingClientRect: () => box,
      contains(other) {
        for (let walker = other; walker !== null; walker = walker.parent) {
          if (walker === node) {
            return true;
          }
        }
        return false;
      },
      compareDocumentPosition(other) {
        return other.order > node.order ? 4 : 2;
      },
      getRootNode: () => root,
      ownerDocument: { defaultView: view },
    };
    nodes.push(node);
    return node;
  };
  return build(make, root);
}

const player = rect(0, 0, 640, 360);

test("an ad container with nothing above it is clear at every sample", () => {
  const container = scene((make) => {
    make({ part: "surface", box: player, layer: 1 });
    make({ part: "controls", box: rect(0, 300, 640, 60), layer: 2 });
    return make({ part: "ad-container", box: rect(0, 0, 640, 300), layer: 3 });
  });
  const result = probeAdLayering({ container, steps: 4 });
  assert.equal(result.clear, true);
  assert.equal(result.samples, 16);
  assert.deepEqual(result.obstructions, []);
  assert.deepEqual(result.rect, { x: 0, y: 0, width: 640, height: 300 });
});

test("chrome drawn over the container is reported by hit test and by overlap", () => {
  const container = scene((make) => {
    make({ part: "ad-band", box: rect(440, 8, 192, 28), layer: 5, hits: false });
    make({ part: "controls", box: rect(0, 200, 640, 100), layer: 5 });
    return make({ part: "ad-container", box: rect(0, 0, 640, 300), layer: 3 });
  });
  const result = probeAdLayering({ container, steps: 4 });
  assert.equal(result.clear, false);
  const hits = result.obstructions.filter((item) => item.kind === "hit");
  assert.ok(hits.length > 0);
  assert.ok(hits.every((item) => item.part === "controls" && item.y >= 200));
  assert.deepEqual(result.obstructions.filter((item) => item.kind === "overlap").map((item) => item.part).sort(), ["ad-band", "controls"]);
});

test("elements below the container, hidden elements and static ones are not obstructions", () => {
  const container = scene((make) => {
    make({ part: "captions", box: rect(0, 250, 640, 40), layer: 2 });
    make({ part: "hidden-display", box: player, layer: 9, display: "none" });
    make({ part: "hidden-visibility", box: player, layer: 9, visibility: "hidden" });
    make({ part: "transparent", box: player, layer: 9, opacity: "0" });
    make({ part: "static", box: player, layer: 9, position: "static" });
    make({ part: "elsewhere", box: rect(0, 310, 640, 50), layer: 9 });
    return make({ part: "ad-container", box: rect(0, 0, 640, 300), layer: 3 });
  });
  const result = probeAdLayering({ container });
  assert.deepEqual(result.obstructions.filter((item) => item.kind === "overlap"), []);
});

test("the container's own descendants and ancestors never count", () => {
  const container = scene((make) => {
    const frame = make({ part: "root", box: player, layer: 1 });
    const inner = make({ part: "ad-container", box: rect(0, 0, 640, 300), layer: 3, parent: frame });
    make({ part: "ima-iframe", box: rect(0, 0, 640, 300), layer: 9, parent: inner });
    return inner;
  });
  const result = probeAdLayering({ container, steps: 2 });
  assert.equal(result.clear, true);
});

test("an equal layer later in document order obstructs and an earlier one does not", () => {
  const later = scene((make) => {
    const target = make({ part: "ad-container", box: rect(0, 0, 640, 300), layer: 3 });
    make({ part: "late", box: rect(0, 0, 50, 50), layer: 3, hits: false });
    return target;
  });
  assert.deepEqual(probeAdLayering({ container: later, steps: 1 }).obstructions.map((item) => item.part), ["late"]);
  const earlier = scene((make) => {
    make({ part: "early", box: rect(0, 0, 50, 50), layer: 3, hits: false });
    return make({ part: "ad-container", box: rect(0, 0, 640, 300), layer: 3 });
  });
  assert.equal(probeAdLayering({ container: earlier, steps: 1 }).clear, true);
});

test("an empty container has no samples and a bad step count falls back to the default", () => {
  const container = scene((make) => make({ part: "ad-container", box: rect(0, 0, 0, 0), layer: 3 }));
  assert.deepEqual(probeAdLayering({ container }), { rect: { x: 0, y: 0, width: 0, height: 0 }, samples: 0, clear: true, obstructions: [] });
  const sized = scene((make) => make({ part: "ad-container", box: rect(0, 0, 100, 100), layer: 3 }));
  assert.equal(probeAdLayering({ container: sized, steps: "x" }).samples, 16);
  assert.equal(probeAdLayering({ container: sized, steps: 1000 }).samples, 256);
  assert.equal(probeAdLayering({ container: sized, steps: 0 }).samples, 1);
});

test("a document without shadow root hit testing falls back to the owner document", () => {
  const container = scene((make) => make({ part: "ad-container", box: rect(0, 0, 100, 100), layer: 3 }));
  const document = { elementsFromPoint: () => [container] };
  const root = { ownerDocument: document, querySelectorAll: () => [] };
  container.getRootNode = () => root;
  const result = probeAdLayering({ container, steps: 2 });
  assert.equal(result.clear, true);
  assert.equal(result.samples, 4);
});

test("the probe needs a container", () => {
  assert.throws(() => probeAdLayering(), TypeError);
  assert.throws(() => probeAdLayering({ container: {} }), TypeError);
});
