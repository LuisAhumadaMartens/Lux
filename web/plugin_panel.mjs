const SUMMARY_SPACE = Object.freeze({ gap: ".35em", padding: ".2em .6em .7em" });

export const PLUGIN_PANEL_STYLE = `
.root .menu[data-plugin] .menu-panel-summary {
  display: grid;
  gap: var(--plugin-summary-gap);
  padding: var(--plugin-summary-padding);
  white-space: normal;
  overflow-wrap: anywhere;
}
.root .menu[data-plugin] .menu-panel-body {
  margin: 0;
  opacity: .76;
}
.root .menu[data-plugin] .menu-panel-result {
  margin: 0;
  color: var(--lux-player-seekbar-played);
  font-size: 108%;
  font-weight: 650;
}
.root .menu[data-plugin] [data-action] {
  justify-content: center;
  border: thin solid currentColor;
  color: var(--lux-player-seekbar-played);
  border-radius: var(--lux-radius-pill);
}
.root .menu[data-plugin] [aria-disabled="true"] {
  opacity: var(--lux-opacity-disabled);
  cursor: not-allowed;
}
.root .menu[data-plugin] .menu-answer {
  flex: none;
  margin-inline-start: auto;
  font-size: 86%;
  opacity: .76;
}
.root .menu[data-plugin] .menu-answer[data-answer="correct"] {
  color: var(--lux-player-seekbar-played);
}
.root .menu[data-plugin] .menu-answer[data-answer="wrong"] {
  text-decoration: line-through;
}
`;

export function pluginPanelSummary(node, element, text) {
  const content = [];
  if (typeof node.body === "string" && node.body.length > 0) {
    content.push(element("p", { class: "menu-panel-body", text: node.body }));
  }
  if (Number.isInteger(node.percentage) && node.percentage >= 0 && node.percentage <= 100) {
    content.push(element("p", { class: "menu-panel-result", text: text("value.percent", { percent: node.percentage }) }));
  }
  if (content.length === 0) return null;
  const summary = element("div", { class: "menu-panel-summary", id: "plugin-panel-summary" }, content);
  for (const [name, value] of Object.entries(SUMMARY_SPACE)) summary.style.setProperty(`--plugin-summary-${name}`, value);
  return summary;
}
