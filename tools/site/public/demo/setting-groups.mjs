const chevron = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="m9 6 6 6-6 6"/></svg>';
const oneAtATime = "engine-settings";

export function groupSettings({ root, filter, model, text }) {
  const groups = [...root.querySelectorAll("fieldset")].map(fieldset => {
    const key = fieldset.dataset.group;
    const details = document.createElement("details");
    const summary = document.createElement("summary");
    const [title, code, changed, count] = ["strong", "code", "span", "small"].map(name => document.createElement(name));
    const keys = [...fieldset.querySelectorAll(".lux-setting")].map(row => row.dataset.key);
    details.className = "setting-group";
    details.name = oneAtATime;
    changed.className = "badge";
    code.textContent = key;
    count.textContent = String(keys.length);
    summary.innerHTML = chevron;
    summary.append(title, code, changed, count);
    fieldset.querySelector("legend").className = "unseen";
    fieldset.replaceWith(details);
    details.append(summary, fieldset);
    return { key, keys, details, title, changed, rows: [...fieldset.querySelectorAll(".lux-setting")] };
  });
  for (const row of groups.flatMap(group => group.rows)) {
    const note = document.createElement("span");
    note.className = "saved";
    row.querySelector(".lux-setting__status").after(note);
    row.querySelector(".lux-setting__status").classList.add("unseen");
    row.addEventListener("input", () => setTimeout(showSaved, 0, row, note));
    row.addEventListener("click", event => event.target.closest(".lux-setting__reset") && showSaved(row, note));
  }

  function showSaved(row, note) {
    note.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="m5 12.5 4.5 4.5L19 7.5"/></svg>';
    note.append(text("Saved"));
    for (const animation of note.getAnimations()) animation.cancel();
    if (model.error(row.dataset.key) === "") note.animate([{ opacity: 1 }, { opacity: 1, offset: .75 }, { opacity: 0 }], 1800);
  }

  const wording = [...root.querySelectorAll(".lux-settings__reset-all,.lux-setting__reset,.lux-setting__apply")].map(element => [element, element.textContent]);
  const empty = document.createElement("p");
  empty.className = "hint";
  root.append(empty);

  function count() {
    for (const { keys, changed } of groups) {
      const amount = keys.filter(key => !model.isDefault(key)).length;
      changed.hidden = amount === 0;
      changed.textContent = amount === 1 ? text("1 changed") : amount+" "+text("changed");
    }
    root.querySelector(".lux-settings__reset-all").hidden = groups.every(({ changed }) => changed.hidden);
  }

  function name() {
    const titles = JSON.parse(root.dataset.titles);
    for (const { key, title } of groups) title.textContent = titles[key] ?? key;
    empty.textContent = text("No setting has that name.");
    for (const [element, words] of wording) element.textContent = text(words);
    count();
  }

  function find() {
    const term = filter.value.toLowerCase().trim();
    let found = 0;
    for (const { details, rows, title } of groups) {
      const whole = term !== "" && title.textContent.toLowerCase().includes(term);
      for (const row of rows) row.hidden = !whole && !row.textContent.toLowerCase().includes(term);
      const shown = rows.filter(row => !row.hidden).length;
      details.hidden = shown === 0;
      if (term === "") details.name = oneAtATime;
      else details.removeAttribute("name");
      details.open = term !== "" && shown > 0;
      found += shown;
    }
    empty.hidden = found > 0;
  }

  filter.addEventListener("input", find);
  model.subscribe(count);
  name();
  find();
  return name;
}
