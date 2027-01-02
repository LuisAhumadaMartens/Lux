export const PLUGIN_PANEL_STYLE = `
.root .menu[data-plugin] .menu-panel-summary {
  display: grid;
  gap: .35em;
  padding: .2em .6em .7em;
  white-space: normal;
  overflow-wrap: anywhere;
}
.root .menu[data-plugin] .menu-panel-body {
  margin: 0;
  opacity: .76;
}
.root .menu[data-plugin] .menu-panel-result {
  margin: 0;
  color: var(--lux-player-menu-plugin-result-foreground);
  font-size: 1.08em;
  font-weight: 650;
}
.root .menu[data-plugin] [data-action] {
  justify-content: center;
  color: var(--lux-player-button-foreground);
  background: var(--lux-player-button-background);
  border: 1px solid currentColor;
  border-radius: 999px;
}
.root .menu[data-plugin] [data-action]:hover:not([aria-disabled="true"]) {
  color: var(--lux-player-button-foreground-hover);
  background: var(--lux-player-button-background-hover);
}
.root .menu[data-plugin] [data-action]:active:not([aria-disabled="true"]) {
  color: var(--lux-player-button-foreground-pressed);
  background: var(--lux-player-button-background-pressed);
}
.root .menu[data-plugin] [data-action]:focus-visible {
  color: var(--lux-player-button-foreground-focus);
  background: var(--lux-player-button-background-focus);
}
.root .menu[data-plugin] [aria-disabled="true"] {
  color: var(--lux-player-menu-plugin-choice-disabled-foreground);
  background: var(--lux-player-button-background-disabled);
  opacity: var(--lux-opacity-disabled, .45);
  cursor: not-allowed;
}
.root .menu[data-plugin] .menu-answer {
  flex: none;
  margin-inline-start: auto;
  font-size: .86em;
  opacity: .76;
}
.root .menu[data-plugin] .menu-answer[data-answer="correct"] {
  color: var(--lux-player-menu-plugin-choice-correct-foreground);
}
.root .menu[data-plugin] .menu-answer[data-answer="wrong"] {
  color: var(--lux-player-menu-plugin-choice-wrong-foreground);
  text-decoration: line-through;
}
.root .menu[data-plugin] [aria-disabled="true"] .menu-answer {
  color: var(--lux-player-menu-plugin-choice-disabled-foreground);
}
.root .menu[data-plugin] [data-action][aria-disabled="true"] {
  color: var(--lux-player-button-foreground-disabled);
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
  return content.length === 0 ? null : element("div", { class: "menu-panel-summary", id: "plugin-panel-summary" }, content);
}
