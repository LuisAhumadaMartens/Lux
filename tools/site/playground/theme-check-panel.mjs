const part = (id) => document.getElementById(id);
const checkerUrl = (name) => new URL(`./checker/${name}`, import.meta.url).href;

const folderInput = part("theme-folder");
const bundleInput = part("theme-bundle");
const strictInput = part("theme-strict");
const statusLine = part("theme-check-status");
const results = part("theme-check-results");

let selection = null;
let latest = 0;

function count(number, noun) {
  return `${number} ${noun}${number === 1 ? "" : "s"}`;
}

function describe({ severity, rule, file, member, message }) {
  const where = [file, member].filter((value) => value !== "").join(" ");
  return `${severity} [${rule}]${where === "" ? "" : ` ${where}`}: ${message}`;
}

function show({ ok, diagnostics }, name) {
  const errors = diagnostics.filter(({ severity }) => severity === "error").length;
  const warnings = diagnostics.length - errors;
  statusLine.textContent = ok
    ? `${name} is accepted with ${count(warnings, "warning")}.`
    : `${name} is rejected with ${count(errors, "error")} and ${count(warnings, "warning")}.`;
  results.replaceChildren(...diagnostics.map((diagnostic) => {
    const item = document.createElement("li");
    item.dataset.severity = diagnostic.severity;
    item.textContent = describe(diagnostic);
    return item;
  }));
}

async function check() {
  if (selection === null) {
    return;
  }
  const current = ++latest;
  const { name, theme, rejection } = selection;
  const strict = strictInput.checked;
  statusLine.textContent = `Checking ${name}…`;
  results.replaceChildren();
  try {
    let result = rejection;
    if (result === undefined) {
      const [{ checkTheme }, { default: createModule }] = await Promise.all([
        import(checkerUrl("theme_check.mjs")),
        import(checkerUrl("lux_theme_check.mjs")),
      ]);
      result = await checkTheme(createModule, theme, { strict });
    }
    if (current === latest) {
      show(result, name);
    }
  } catch (error) {
    if (current === latest) {
      statusLine.textContent = `${name} could not be checked: ${error.message}`;
    }
  }
}

async function choose(input, chosen, name) {
  input.value = "";
  const current = ++latest;
  selection = null;
  try {
    const { readSelection } = await import(checkerUrl("theme_check.mjs"));
    const read = await readSelection(chosen);
    if (current === latest) {
      selection = { name, ...read };
      await check();
    }
  } catch (error) {
    if (current === latest) {
      statusLine.textContent = `${name} could not be read: ${error.message}`;
    }
  }
}

async function start() {
  const module = await fetch(checkerUrl("lux_theme_check.wasm"), { method: "HEAD" });
  if (!module.ok) {
    statusLine.textContent = "Theme checking is not available in this build.";
    return;
  }
  folderInput.addEventListener("change", () => {
    const files = Array.from(folderInput.files);
    if (files.length > 0) {
      choose(folderInput, { files }, files[0].webkitRelativePath.split("/")[0] || "The folder");
    }
  });
  bundleInput.addEventListener("change", () => {
    const [bundle] = bundleInput.files;
    if (bundle !== undefined) {
      choose(bundleInput, { bundle }, bundle.name);
    }
  });
  strictInput.addEventListener("change", check);
  folderInput.disabled = bundleInput.disabled = strictInput.disabled = false;
  statusLine.textContent = "Choose a theme folder or a .lux bundle. Nothing is uploaded.";
}

start().catch((error) => {
  statusLine.textContent = `Theme checking is not available: ${error.message}`;
});
