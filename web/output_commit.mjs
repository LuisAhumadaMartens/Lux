const records = new WeakMap();

function record(element) {
  let entry = records.get(element);
  if (entry === undefined) {
    entry = { path: null, selection: null, listeners: new Set() };
    records.set(element, entry);
  }
  return entry;
}

export function committedOutputFor(element) {
  return element !== null && typeof element === "object" ? records.get(element)?.path ?? null : null;
}

export function committedOutputReasonFor(element) {
  const entry = element !== null && typeof element === "object" ? records.get(element) : undefined;
  return entry !== undefined && entry.path !== null && entry.selection?.path === entry.path
    ? entry.selection.reason
    : null;
}

export function reportOutputSelection(element, path, reason) {
  if (element === null || typeof element !== "object") {
    return;
  }
  record(element).selection = { path, reason };
}

export function reportOutputCommit(element, path) {
  if (element === null || typeof element !== "object") {
    return;
  }
  const entry = record(element);
  if (path === null) {
    entry.selection = null;
  }
  if (entry.path === path) {
    return;
  }
  entry.path = path;
  for (const listener of [...entry.listeners]) {
    listener(path);
  }
}

export function observeOutputCommit(element, listener) {
  if (element === null || typeof element !== "object") {
    return () => {};
  }
  const entry = record(element);
  entry.listeners.add(listener);
  return () => {
    entry.listeners.delete(listener);
  };
}
