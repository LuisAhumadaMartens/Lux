const loads = new WeakMap();

export function loadImaScript({ document: doc, scope, url, timeoutMs, label, namespacePath, find, fail }) {
  const present = find(scope);
  if (present) {
    return Promise.resolve(present);
  }
  if (!doc) {
    return Promise.reject(fail(`No document to load the ${label} into`));
  }
  let byUrl = loads.get(doc);
  if (!byUrl) {
    byUrl = new Map();
    loads.set(doc, byUrl);
  }
  const cached = byUrl.get(url);
  if (cached) {
    return cached;
  }
  const load = new Promise((resolve, reject) => {
    const script = doc.createElement("script");
    let timer;
    const finish = (error) => {
      scope.clearTimeout(timer);
      script.onload = null;
      script.onerror = null;
      if (error) {
        script.remove();
        byUrl.delete(url);
        reject(error);
        return;
      }
      const namespace = find(scope);
      if (namespace) {
        resolve(namespace);
      } else {
        byUrl.delete(url);
        reject(fail(`The ${label} loaded without ${namespacePath}`));
      }
    };
    timer = scope.setTimeout(
      () => finish(fail(`The ${label} did not load within ${timeoutMs} ms`)),
      timeoutMs,
    );
    script.onload = () => finish(null);
    script.onerror = () => finish(fail(`The ${label} request failed or was blocked`));
    script.async = true;
    script.src = url;
    doc.head.append(script);
  });
  byUrl.set(url, load);
  return load;
}
