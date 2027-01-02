export const HDR_BADGE_VALUES = Object.freeze({
  "--hdr-badge-foreground": "rgba(255, 255, 255, .78)",
  "--hdr-badge-padding-block": "3px",
  "--hdr-badge-padding-inline": "5px",
  "--hdr-badge-stroke": "1.5px",
  "--hdr-badge-outline": "rgba(255, 255, 255, .62)",
  "--hdr-badge-radius": "6px",
  "--hdr-badge-font-size": "10px",
  "--hdr-badge-letter-spacing": ".4px",
  "--hdr-badge-edge-fill": "#fff",
  "--hdr-badge-edge-foreground": "#0c1020",
  "--hdr-badge-remote-fill": "rgba(255, 255, 255, .2)",
  "--hdr-badge-focus-ring-width": "4px",
  "--hdr-badge-focus-shadow": "0 4px 16px 4px rgba(0, 0, 0, .3)",
  "--hdr-badge-reach-inline": "8px",
  "--hdr-badge-reach-block": "12px",
});

export const HDR_BADGE_STYLE = `
button[data-control="hdr"] {
  padding: 0;
  gap: 0;
  color: var(--hdr-badge-foreground);
  background: transparent;
}
button[data-control="hdr"] > .icon {
  display: none;
}
.root[data-control-spacing]:not([data-ad]) .controls .row button[data-control="hdr"] {
  min-width: 0;
  min-height: 0;
  margin: calc(-1 * var(--hdr-badge-reach-block)) calc(-1 * var(--hdr-badge-reach-inline));
  padding: var(--hdr-badge-reach-block) var(--hdr-badge-reach-inline);
}
.root[data-touch-edge]:not([data-ad]) .region[data-region="bottom"] .row button[data-control="hdr"] {
  margin: calc(-1 * var(--control-badge-above)) calc(-1 * var(--control-badge-across)) calc(-1 * var(--control-badge-below));
  padding: var(--control-badge-above) var(--control-badge-across) var(--control-badge-below);
}
button[data-control="hdr"] .label {
  display: inline-flex;
  align-items: center;
  padding: var(--hdr-badge-padding-block) var(--hdr-badge-padding-inline);
  border-width: var(--hdr-badge-stroke);
  border-style: solid;
  border-color: var(--hdr-badge-outline);
  border-radius: var(--hdr-badge-radius);
  color: inherit;
  font-size: var(--hdr-badge-font-size);
  font-weight: 700;
  letter-spacing: var(--hdr-badge-letter-spacing);
  line-height: 1;
  white-space: nowrap;
  transition: background .15s;
}
:where(.root:not([data-touch-input])) button[data-control="hdr"]:hover {
  color: var(--hdr-badge-edge-fill);
  background: transparent;
}
:where(.root:not([data-touch-input])) button[data-control="hdr"]:hover .label {
  border-color: var(--hdr-badge-edge-fill);
}
button[data-control="hdr"][aria-pressed="true"] .label {
  border-color: var(--hdr-badge-edge-fill);
  background: var(--hdr-badge-edge-fill);
  color: var(--hdr-badge-edge-foreground);
}
.root:has(:focus-visible) button[data-control="hdr"][aria-pressed="true"]:not(:focus-visible) .label,
.root[data-layout="tv"] button[data-control="hdr"][aria-pressed="true"]:not(:focus-visible) .label {
  background: var(--hdr-badge-remote-fill);
  color: var(--hdr-badge-edge-fill);
}
.root:has(:focus-visible) button[data-control="hdr"] .label,
.root[data-layout="tv"] button[data-control="hdr"] .label {
  transition: transform .14s, background .12s, box-shadow .14s, color .1s, opacity .12s;
}
button[data-control="hdr"]:focus-visible .label {
  outline: none;
  transform: scale(1.12);
  border-color: var(--hdr-badge-edge-fill);
  background: var(--hdr-badge-edge-fill);
  box-shadow: 0 0 0 var(--hdr-badge-focus-ring-width) var(--hdr-badge-edge-fill),
    var(--hdr-badge-focus-shadow);
  color: var(--hdr-badge-edge-foreground);
}
button[data-control="hdr"]:focus-visible {
  outline: none;
}
.root[data-motion="reduced"] button[data-control="hdr"] .label {
  transition: none;
}
`;
