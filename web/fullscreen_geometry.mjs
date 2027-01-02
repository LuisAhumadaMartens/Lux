export function elementRect(node) {
  return node.getBoundingClientRect();
}

function hostScale(measured, expected) {
  if (Math.abs(measured - expected) <= .5) return 1;
  const ratio = expected > 0 && measured > 0 ? measured / expected : 1;
  return ratio >= .995 && ratio <= 1.005 ? 1 : ratio;
}

export function fullscreenHostScale(bounds, width, height, turned) {
  return hostScales(bounds, turned ? height : width, turned ? width : height);
}

function hostScales(bounds, width, height) {
  const x = hostScale(bounds.width, width);
  const y = hostScale(bounds.height, height);
  if (x !== y && x !== 1 && y !== 1 && width > 0 && height > 0
    && Math.abs(x - y) <= (x / width + y / height) / 2) {
    const uniform = width >= height ? x : y;
    return { x: uniform, y: uniform };
  }
  return { x, y };
}

export function playerSpace(bounds, width, height, angle = 0, scale = 1) {
  if (angle === 0 && scale === 1 && hostScale(bounds.width, width) === 1
    && hostScale(bounds.height, height) === 1) return null;
  const radians = angle * Math.PI / 180;
  const cosine = angle === 90 ? 0 : Math.cos(radians);
  const sine = angle === 90 ? 1 : Math.sin(radians);
  const centreX = bounds.left + bounds.width / 2;
  const centreY = bounds.top + bounds.height / 2;
  const across = Math.abs(cosine);
  const down = Math.abs(sine);
  const host = hostScales(bounds, scale * (across * width + down * height), scale * (down * width + across * height));
  const scaleX = scale * host.x;
  const scaleY = scale * host.y;
  const determinant = across * across - down * down;
  const vector = (x, y, pixels = true) => {
    if (pixels) {
      x /= scaleX;
      y /= scaleY;
    }
    return { x: cosine * x + sine * y, y: cosine * y - sine * x };
  };
  const point = (x, y) => {
    const offset = vector(x - centreX, y - centreY);
    return { x: width / 2 + offset.x, y: height / 2 + offset.y };
  };
  const rect = (box, element) => {
    const centre = point(box.left + box.width / 2, box.top + box.height / 2);
    const acrossBox = box.width / scaleX;
    const downBox = box.height / scaleY;
    const w = Math.abs(determinant) < .01 ? element.offsetWidth ?? element.clientWidth
      : Math.max(0, (across * acrossBox - down * downBox) / determinant);
    const h = Math.abs(determinant) < .01 ? element.offsetHeight ?? element.clientHeight
      : Math.max(0, (across * downBox - down * acrossBox) / determinant);
    const x = centre.x - w / 2;
    const y = centre.y - h / 2;
    return { x, y, left: x, top: y, width: w, height: h, right: x + w, bottom: y + h };
  };
  return { point, rect, vector };
}

export function fullscreenTurnFrames(before, after, wasTurned, turned, { x = 1, y = 1 } = {}) {
  const width = wasTurned ? before.height / y : before.width / x;
  const height = wasTurned ? before.width / x : before.height / y;
  const finalWidth = turned ? after.height / y : after.width / x;
  const finalHeight = turned ? after.width / x : after.height / y;
  const dx = (before.left + before.width / 2 - after.left - after.width / 2) / x
    - (turned ? 0 : (width - finalWidth) / 2);
  const dy = (before.top + before.height / 2 - after.top - after.height / 2) / y
    - (turned ? 0 : (height - finalHeight) / 2);
  const translate = turned ? "calc(-50% + " : "calc(0px + ";
  return [
    { width: `${width}px`, height: `${height}px`,
      translate: `${translate}${dx}px) ${translate}${dy}px)`, rotate: wasTurned ? "90deg" : "0deg" },
    { width: `${finalWidth}px`, height: `${finalHeight}px`,
      translate: turned ? "-50% -50%" : "0px 0px", rotate: turned ? "90deg" : "0deg" },
  ];
}
