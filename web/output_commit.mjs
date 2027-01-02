const records = new WeakMap();

function record(element) {
  let entry = records.get(element);
  if (entry === undefined) {
    entry = { path: null, reason: null, pendingSelection: null, listeners: new Set() };
    records.set(element, entry);
  }
  return entry;
}

export function committedOutputFor(element) {
  return element !== null && typeof element === "object" ? records.get(element)?.path ?? null : null;
}

export function committedOutputReasonFor(element) {
  return element !== null && typeof element === "object" ? records.get(element)?.reason ?? null : null;
}

export function reportOutputSelection(element, path, reason) {
  if (element === null || typeof element !== "object") {
    return;
  }
  record(element).pendingSelection = { path, reason };
}

export function reportOutputCommit(element, path) {
  if (element === null || typeof element !== "object") {
    return;
  }
  const entry = record(element);
  const changed = entry.path !== path;
  if (path !== null && entry.pendingSelection?.path === path) {
    entry.reason = entry.pendingSelection.reason;
    entry.pendingSelection = null;
  } else if (changed || path === null) {
    entry.reason = null;
    entry.pendingSelection = null;
  }
  if (!changed) {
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
