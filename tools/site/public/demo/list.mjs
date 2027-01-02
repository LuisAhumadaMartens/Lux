const fadeLength = 64;
const nameLength = 40;

export function fadeEdges(list) {
  const measure = () => {
    const sideways = list.scrollWidth > list.clientWidth;
    const [at, length, seen] = sideways ? [list.scrollLeft, list.scrollWidth, list.clientWidth] : [list.scrollTop, list.scrollHeight, list.clientHeight];
    list.toggleAttribute("data-sideways", sideways);
    list.style.setProperty("--before", Math.min(fadeLength, Math.max(0, at))+"px");
    list.style.setProperty("--after", Math.min(fadeLength, Math.max(0, length-seen-at))+"px");
  };
  list.addEventListener("scroll", measure, { passive: true });
  new ResizeObserver(measure).observe(list);
  new MutationObserver(measure).observe(list, { childList: true });
  measure();
}

export function bringIntoList(list, tile) {
  const [outer, inner] = [list.getBoundingClientRect(), tile.getBoundingClientRect()];
  const step = (start, end, from, to, clear) => start < from+clear ? start-from-clear : Math.max(0, end-to+fadeLength);
  if (list.hasAttribute("data-sideways")) list.scrollBy({ left: step(inner.left, inner.right, outer.left, outer.right, fadeLength) });
  else list.scrollBy({ top: step(inner.top, inner.bottom, outer.top, outer.bottom, fadeLength+nameLength) });
}
