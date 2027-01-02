export function readAddress({ names, firstTheme, inputs, usual }) {
  const wanted = new URLSearchParams(location.hash.slice(1));
  const theme = names.has(wanted.get("theme")) ? wanted.get("theme") : firstTheme;
  for (const input of inputs()) {
    if (input.type === "checkbox") input.checked = wanted.has(input.name) ? wanted.get(input.name) === "on" : input.defaultChecked;
    else if (wanted.has(input.name) ? wanted.get(input.name) === input.value : input.name !== "text" && usual(input)) input.checked = true;
  }
  return theme;
}

export function writeAddress({ theme, firstTheme, inputs, usual }) {
  const values = inputs().filter(input => input.checked !== usual(input) && (input.type === "checkbox" || input.checked) && input.name !== "text")
    .map(input => [input.name, input.type === "checkbox" ? input.checked ? "on" : "off" : input.value]);
  if (theme !== firstTheme) values.unshift(["theme", theme]);
  history.replaceState(null, "", location.pathname + location.search + (values.length > 0 ? "#" + new URLSearchParams(values) : ""));
}
