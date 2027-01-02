import { optionLabel } from "../theme-option-labels.mjs";

export function showOptions({ root, theme, player, text, chosen }) {
  const values = new Map(player.getSetting("ui.theme.options").map(entry => entry.split("=")));
  root.replaceChildren(...theme.options.map(option => {
    const choice = document.createElement("div");
    const label = document.createElement("span");
    const words = document.createElement("div");
    const name = option.key[0].toUpperCase() + option.key.slice(1).replaceAll("_", " ");
    label.textContent = text(optionLabel(name));
    choice.className = "choice";
    choice.setAttribute("role", "group");
    choice.setAttribute("aria-label", label.textContent);
    words.className = "words";
    for (const value of option.values) {
      const word = document.createElement("label");
      const input = document.createElement("input");
      Object.assign(input, { type: "radio", name: "option-" + option.key, value, checked: (values.get(option.key) ?? option.default) === value });
      input.addEventListener("change", () => {
        const entries = theme.options.map(({ key }) => [key, chosen("option-" + key)]);
        player.setSetting("ui.theme.options", entries.filter(([key, picked]) => picked !== theme.options.find(item => item.key === key).default).map(entry => entry.join("=")));
      });
      word.append(input, text(optionLabel(value)));
      words.append(word);
    }
    choice.append(label, words);
    return choice;
  }));
}
