export function isWheelNotch(event) {
  const y = Math.abs(event.deltaY);
  const wheel = Math.abs(event.wheelDeltaY || 0);
  if (event.deltaX || !y) return false;
  return event.deltaMode === 1
    || (wheel >= 120 && wheel % 120 === 0 && Math.abs(wheel - 3 * y) > 0.5)
    || (y >= 50 && Number.isInteger(y) && wheel % 120 === 0)
    || (!Number.isInteger(y) && Math.abs(y / 4.000244140625 - Math.round(y / 4.000244140625)) < 1e-6);
}
