const records = new WeakMap();

function record(element) {
  let entry = records.get(element);
  if (entry === undefined) {
    entry = { path: null, listeners: new Set() };
    records.set(element, entry);
  }
  return entry;
}

export function committedOutputFor(element) {
  return element !== null && typeof element === "object" ? records.get(element)?.path ?? null : null;
}

export function reportOutputCommit(element, path) {
  if (element === null || typeof element !== "object") {
    return;
  }
  const entry = record(element);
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
