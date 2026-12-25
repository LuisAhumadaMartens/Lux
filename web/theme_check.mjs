export const themeCheckLimits = Object.freeze({
  files: 512,
  folderBytes: 2 * 1024 * 1024,
  bundleBytes: 8 * 1024 * 1024,
});

function rejected(rule, message) {
  return { ok: false, diagnostics: [{ severity: "error", rule, file: "", member: "", message }] };
}

function pathSegments(path) {
  const segments = path.split("/");
  if (segments.some((segment) => segment === "" || segment === "." || segment === "..")) {
    throw new RangeError(`"${path}" is not the path of a file inside a theme folder`);
  }
  return segments;
}

export function selectedPath(file) {
  const path = file.webkitRelativePath || file.name;
  return path.slice(path.indexOf("/") + 1);
}

export async function readSelection(selection) {
  if (selection.bundle !== undefined) {
    if (selection.bundle.size > themeCheckLimits.bundleBytes) {
      return { rejection: rejected("theme.bundle.size", "the bundle is larger than a theme bundle may be") };
    }
    return { theme: { bundle: new Uint8Array(await selection.bundle.arrayBuffer()) } };
  }
  const { files } = selection;
  if (files.length > themeCheckLimits.files) {
    return { rejection: rejected("theme.limit.files", `a theme has at most ${themeCheckLimits.files} files`) };
  }
  if (files.reduce((total, file) => total + file.size, 0) > themeCheckLimits.folderBytes) {
    return { rejection: rejected("theme.limit.size", "the folder is larger than a theme may be") };
  }
  const entries = await Promise.all(files.map(async (file) => (
    { path: selectedPath(file), bytes: new Uint8Array(await file.arrayBuffer()) }
  )));
  return { theme: { files: entries } };
}

function writeFolder(fileSystem, root, files) {
  const directories = new Set([root]);
  fileSystem.mkdir(root);
  for (const { path, bytes } of files) {
    const segments = pathSegments(path);
    let directory = root;
    for (const segment of segments.slice(0, -1)) {
      directory = `${directory}/${segment}`;
      if (!directories.has(directory)) {
        fileSystem.mkdir(directory);
        directories.add(directory);
      }
    }
    fileSystem.writeFile(`${directory}/${segments.at(-1)}`, bytes);
  }
}

export async function checkTheme(createModule, theme, { strict = false } = {}) {
  const module = await createModule();
  let input = "/theme";
  if (theme.bundle !== undefined) {
    input = "/theme.lux";
    module.FS.writeFile(input, theme.bundle);
  } else {
    writeFolder(module.FS, input, theme.files);
  }
  return JSON.parse(module.ccall("lux_theme_check", "string", ["string", "number"], [input, strict ? 1 : 0]));
}
