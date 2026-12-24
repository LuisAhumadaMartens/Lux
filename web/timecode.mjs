const DIGITS = "0123456789";
const UNIFORM_TOLERANCE_PX = 0.01;

export function measureDigitCell(measure) {
  let widest = 0;
  let narrowest = Number.POSITIVE_INFINITY;
  for (const digit of DIGITS) {
    const width = measure(digit);
    if (!Number.isFinite(width) || width <= 0) {
      return { cell: 0, uniform: true };
    }
    widest = Math.max(widest, width);
    narrowest = Math.min(narrowest, width);
  }
  return { cell: widest, uniform: widest - narrowest <= UNIFORM_TOLERANCE_PX };
}

export function timecodeSegments(text) {
  const segments = [];
  for (const character of text) {
    const digit = character >= "0" && character <= "9";
    const last = segments[segments.length - 1];
    if (last !== undefined && last.digit === digit && !digit) {
      last.text += character;
    } else {
      segments.push({ text: character, digit });
    }
  }
  return segments;
}

export function timecodeWidth(text, measure, cell) {
  let width = 0;
  for (const segment of timecodeSegments(text)) {
    width += segment.digit && cell > 0 ? cell : measure(segment.text);
  }
  return width;
}

export function renderTimecode(container, text, cells, createNode) {
  if (cells === null || cells.uniform || cells.cell <= 0) {
    container.textContent = text;
    return;
  }
  container.replaceChildren(...timecodeSegments(text).map((segment) => {
    if (!segment.digit) {
      return createNode(segment.text, null);
    }
    return createNode(segment.text, cells.cell);
  }));
}
