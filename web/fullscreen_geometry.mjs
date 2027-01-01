export function elementRect(node) {
  return node.getBoundingClientRect();
}

export function playerSpace(bounds, width, height, angle = 90, scale = 1) {
  const radians = angle * Math.PI / 180;
  const cosine = angle === 90 ? 0 : Math.cos(radians);
  const sine = angle === 90 ? 1 : Math.sin(radians);
  const centreX = bounds.left + bounds.width / 2;
  const centreY = bounds.top + bounds.height / 2;
  const across = Math.abs(cosine);
  const down = Math.abs(sine);
  const determinant = across * across - down * down;
  const vector = (x, y) => ({ x: cosine * x + sine * y, y: cosine * y - sine * x });
  const point = (x, y) => {
    const offset = vector(x - centreX, y - centreY);
    return { x: width / 2 + offset.x / scale, y: height / 2 + offset.y / scale };
  };
  const rect = (box, element) => {
    const centre = point(box.left + box.width / 2, box.top + box.height / 2);
    const w = Math.abs(determinant) < .01 ? element.offsetWidth ?? element.clientWidth
      : Math.max(0, (across * box.width - down * box.height) / determinant / scale);
    const h = Math.abs(determinant) < .01 ? element.offsetHeight ?? element.clientHeight
      : Math.max(0, (across * box.height - down * box.width) / determinant / scale);
    const x = centre.x - w / 2;
    const y = centre.y - h / 2;
    return { x, y, left: x, top: y, width: w, height: h, right: x + w, bottom: y + h };
  };
  return { point, rect, vector };
}

export function fullscreenTurnFrames(before, after, wasTurned, turned) {
  const dx = before.left + before.width / 2 - after.left - after.width / 2;
  const dy = before.top + before.height / 2 - after.top - after.height / 2;
  const scale = (wasTurned ? before.height : before.width) / (turned ? after.height : after.width);
  const translate = turned ? "calc(-50% + " : "calc(0px + ";
  return [
    { translate: `${translate}${dx}px) ${translate}${dy}px)`, rotate: wasTurned ? "90deg" : "0deg", scale: String(scale) },
    { translate: turned ? "-50% -50%" : "0px 0px", rotate: turned ? "90deg" : "0deg", scale: "1" },
  ];
}
