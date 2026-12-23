const DEFAULT_STEPS = 4;
const MAX_STEPS = 16;

function clampSteps(value) {
  const number = Math.trunc(Number(value));
  if (!Number.isFinite(number)) {
    return DEFAULT_STEPS;
  }
  return Math.min(MAX_STEPS, Math.max(1, number));
}

function label(node) {
  return node.getAttribute?.("part") || node.getAttribute?.("class") || node.localName || "";
}

function layer(style) {
  const value = Number.parseInt(style.zIndex, 10);
  return Number.isFinite(value) ? value : 0;
}

function intersects(a, b) {
  return Math.min(a.right, b.right) - Math.max(a.left, b.left) > 0 && Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top) > 0;
}

function hitTest(root, x, y) {
  if (typeof root.elementsFromPoint === "function") {
    return root.elementsFromPoint(x, y);
  }
  return root.ownerDocument?.elementsFromPoint?.(x, y) ?? [];
}

function samplePoints(rect, steps) {
  const points = [];
  for (let row = 0; row < steps; row += 1) {
    for (let column = 0; column < steps; column += 1) {
      points.push([
        rect.left + ((column + 0.5) / steps) * rect.width,
        rect.top + ((row + 0.5) / steps) * rect.height,
      ]);
    }
  }
  return points;
}

function overlaps(container, root, rect, view) {
  const style = view.getComputedStyle(container);
  const containerLayer = layer(style);
  const found = [];
  for (const node of root.querySelectorAll("*")) {
    if (node === container || container.contains(node) || node.contains(container)) {
      continue;
    }
    const nodeStyle = view.getComputedStyle(node);
    if (nodeStyle.position === "static" || nodeStyle.display === "none" || nodeStyle.visibility === "hidden" || Number(nodeStyle.opacity) === 0) {
      continue;
    }
    const nodeLayer = layer(nodeStyle);
    const above = nodeLayer > containerLayer
      || (nodeLayer === containerLayer && (container.compareDocumentPosition(node) & 4) !== 0);
    if (above && intersects(node.getBoundingClientRect(), rect)) {
      found.push({ kind: "overlap", part: label(node) });
    }
  }
  return found;
}

export function probeAdLayering({ container, steps = DEFAULT_STEPS } = {}) {
  if (!container || typeof container.getBoundingClientRect !== "function") {
    throw new TypeError("probeAdLayering needs the ad container element");
  }
  const root = container.getRootNode();
  const view = container.ownerDocument?.defaultView ?? globalThis;
  const box = container.getBoundingClientRect();
  const rect = { left: box.left, top: box.top, right: box.right, bottom: box.bottom, width: box.width, height: box.height };
  const obstructions = [];
  let samples = 0;
  if (rect.width > 0 && rect.height > 0) {
    for (const [x, y] of samplePoints(rect, clampSteps(steps))) {
      samples += 1;
      const top = hitTest(root, x, y)[0];
      if (top !== undefined && top !== container && !container.contains(top)) {
        obstructions.push({ kind: "hit", part: label(top), x, y });
      }
    }
    obstructions.push(...overlaps(container, root, rect, view));
  }
  return {
    rect: { x: rect.left, y: rect.top, width: rect.width, height: rect.height },
    samples,
    clear: obstructions.length === 0,
    obstructions,
  };
}
