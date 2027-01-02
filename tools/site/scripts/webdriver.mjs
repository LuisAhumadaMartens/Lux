import { setTimeout as pause } from "node:timers/promises";

const jsonHeaders = { "content-type": "application/json" };

export class WebDriverError extends Error {
  constructor(status, value) {
    super(`${value?.error ?? "webdriver error"}: ${value?.message ?? JSON.stringify(value)}`);
    this.name = "WebDriverError";
    this.status = status;
    this.code = value?.error;
  }
}

export class WebDriverSession {
  #endpoint;
  #id;
  #capabilities;
  #commandTimeout;

  constructor(endpoint, id, capabilities, commandTimeout) {
    this.#endpoint = endpoint;
    this.#id = id;
    this.#capabilities = capabilities;
    this.#commandTimeout = commandTimeout;
  }

  static async create(endpoint, alwaysMatch, { attempts = 1, onRetry, commandTimeout } = {}) {
    for (let attempt = 1; ; attempt += 1) {
      try {
        const response = await request(endpoint, "POST", "/session", { capabilities: { alwaysMatch } });
        return new WebDriverSession(endpoint, response.sessionId, response.capabilities ?? {}, commandTimeout);
      } catch (error) {
        if (attempt >= attempts || error?.code !== "session not created") {
          throw error;
        }
        await onRetry?.(attempt, error);
      }
    }
  }

  get id() {
    return this.#id;
  }

  get browserName() {
    return this.#capabilities.browserName ?? null;
  }

  get browserVersion() {
    return this.#capabilities.browserVersion ?? null;
  }

  command(method, path, body) {
    const signal = this.#commandTimeout === undefined ? undefined : AbortSignal.timeout(this.#commandTimeout);
    return request(this.#endpoint, method, `/session/${this.#id}${path}`, body, signal);
  }

  navigate(url) {
    return this.command("POST", "/url", { url });
  }

  setWindowRect(rect) {
    return this.command("POST", "/window/rect", rect);
  }

  executeAsync(script, args = []) {
    return this.command("POST", "/execute/async", { script, args });
  }

  screenshot() {
    return this.command("GET", "/screenshot");
  }

  source() {
    return this.command("GET", "/source");
  }

  click(x, y) {
    return this.command("POST", "/actions", {
      actions: [{
        type: "pointer",
        id: "mouse",
        parameters: { pointerType: "mouse" },
        actions: [
          { type: "pointerMove", duration: 0, origin: "viewport", x: Math.round(x), y: Math.round(y) },
          { type: "pointerDown", button: 0 },
          { type: "pointerUp", button: 0 },
        ],
      }],
    });
  }

  async responds(timeout = 10000) {
    try {
      await request(this.#endpoint, "GET", `/session/${this.#id}/url`, undefined, AbortSignal.timeout(timeout));
      return true;
    } catch {
      return false;
    }
  }

  async end({ signal } = {}) {
    await request(this.#endpoint, "DELETE", `/session/${this.#id}`, undefined, signal);
  }
}

export class ReplaceableSession {
  #open;
  #onLost;
  #timeout;
  #current;

  constructor(open, { onLost, timeout = 10000 } = {}) {
    this.#open = open;
    this.#onLost = onLost;
    this.#timeout = timeout;
  }

  async start() {
    this.#current ??= await this.#open();
    return this.#current.session;
  }

  async run(task, { attempts = 2 } = {}) {
    for (let attempt = 1; ; attempt += 1) {
      const session = await this.start();
      try {
        return await task(session);
      } catch (error) {
        if (await session.responds(this.#timeout)) {
          throw error;
        }
        await this.close();
        if (attempt >= attempts) {
          throw error;
        }
        await this.#onLost?.(attempt, error);
      }
    }
  }

  async close() {
    const current = this.#current;
    this.#current = undefined;
    if (!current) {
      return;
    }
    try {
      await current.session.end({ signal: AbortSignal.timeout(this.#timeout) });
    } catch (error) {
      console.log(`WebDriver session did not end cleanly: ${error.code ?? error.name}`);
    } finally {
      if (current.stopDriver) {
        current.stopDriver();
      } else {
        current.driver?.kill();
      }
    }
  }
}

export async function waitForWebDriver(endpoint, { signal, timeout = 60000, sleep = pause } = {}) {
  const deadline = AbortSignal.timeout(timeout);
  const startup = signal ? AbortSignal.any([signal, deadline]) : deadline;
  let lastFailure;
  try {
    while (true) {
      startup.throwIfAborted();
      try {
        const probe = AbortSignal.any([startup, AbortSignal.timeout(3000)]);
        const status = await request(endpoint, "GET", "/status", undefined, probe);
        if (status?.ready === true) {
          return;
        }
        lastFailure = new Error(status?.message || "WebDriver is not ready");
      } catch (error) {
        if (!startup.aborted) {
          lastFailure = error.cause ?? error;
        }
      }
      await sleep(250, undefined, { signal: startup });
    }
  } catch (error) {
    signal?.throwIfAborted();
    if (deadline.aborted) {
      throw new Error(`WebDriver did not become ready within ${timeout} ms`, { cause: lastFailure ?? error });
    }
    throw error;
  }
}

async function request(endpoint, method, path, body, signal) {
  const response = await fetch(`${endpoint}${path}`, {
    method,
    headers: jsonHeaders,
    body: body === undefined ? undefined : JSON.stringify(body),
    signal,
  });
  const text = await response.text();
  let payload;
  try {
    payload = JSON.parse(text);
  } catch {
    throw new WebDriverError(response.status, { error: "invalid response", message: text.slice(0, 200) });
  }
  if (!response.ok || payload?.value?.error) {
    throw new WebDriverError(response.status, payload?.value);
  }
  return payload.value;
}

export async function launchWebDriver(start, { attempts = 1, onRetry, ...readiness } = {}) {
  for (let attempt = 1; ; attempt += 1) {
    const { driver, endpoint } = await start();
    const startup = new AbortController();
    const onExit = (code, signal) => startup.abort(new Error(`WebDriver exited with ${signal ?? code}`));
    const onError = (error) => startup.abort(error);
    driver.once("exit", onExit);
    driver.once("error", onError);
    try {
      await waitForWebDriver(endpoint, { ...readiness, signal: startup.signal });
      return { driver, endpoint };
    } catch (error) {
      driver.kill("SIGKILL");
      if (attempt >= attempts) {
        throw error;
      }
      await onRetry?.(attempt, error);
    } finally {
      driver.off("exit", onExit);
      driver.off("error", onError);
    }
  }
}

function settle(script) {
  return `
    const [argument, done] = arguments;
    const page = typeof window === "object" ? window : globalThis;
    const run = (globalThis) => (${Function.prototype.toString.call(script)})(argument);
    Promise.resolve()
      .then(() => run(page))
      .then((value) => done({ ok: true, value: value === undefined ? null : value }),
        (error) => {
          const message = String(error);
          const stack = typeof error?.stack === "string" ? error.stack : "";
          const details = stack && !stack.includes(message) ? message + "\\n" + stack : stack || message;
          done({ ok: false, message: details });
        });
  `;
}

export class WebDriverPage {
  #session;

  constructor(session) {
    this.#session = session;
  }

  get session() {
    return this.#session;
  }

  async goto(url) {
    await this.#session.navigate(url);
  }

  async evaluate(script, argument) {
    if (typeof script !== "function") {
      throw new TypeError("WebDriverPage runs functions, not source strings");
    }
    const outcome = await this.#session.executeAsync(settle(script), [argument ?? null]);
    if (!outcome.ok) {
      throw new Error(outcome.message);
    }
    return outcome.value;
  }

  async waitForFunction(script, argument, { timeout = 30000, interval = 50, now = Date.now, sleep = delay } = {}) {
    const deadline = now() + timeout;
    for (;;) {
      const value = await this.evaluate(script, argument);
      if (value) {
        return value;
      }
      if (now() >= deadline) {
        throw new Error(`Timed out after ${timeout} ms waiting for ${String(script).slice(0, 120)}`);
      }
      await sleep(interval);
    }
  }

  async clickCentre(selector) {
    const rect = await this.evaluate(({ path }) => {
      let root = document;
      let target = null;
      for (const part of path) {
        target = root.querySelector(part);
        if (target === null) {
          return null;
        }
        root = target.shadowRoot ?? target;
      }
      const box = target.getBoundingClientRect();
      return { x: box.x + box.width / 2, y: box.y + box.height / 2, width: box.width, height: box.height };
    }, { path: selector });
    if (rect === null || rect.width === 0 || rect.height === 0) {
      throw new Error(`No visible element for ${selector.join(" >> ")}`);
    }
    await this.#session.click(rect.x, rect.y);
  }

  async clickFrameCentre(framePath, selector) {
    const frameId = await this.#elementId(framePath);
    const offset = await this.evaluate((path) => {
      const frame = path.reduce((root, part) => (root.shadowRoot ?? root).querySelector(part), document);
      const rect = frame.getBoundingClientRect();
      return { x: rect.left + frame.clientLeft, y: rect.top + frame.clientTop };
    }, framePath);
    await this.#session.command("POST", "/frame", { id: { "element-6066-11e4-a52e-4f735466cecf": frameId } });
    let centre;
    try {
      centre = await this.waitForFunction((selector) => {
        const rect = document.querySelector(selector)?.getBoundingClientRect();
        return rect?.width > 0 && rect.height > 0
          ? { x: rect.left + rect.width / 2, y: rect.top + rect.height / 2 }
          : null;
      }, selector);
    } finally {
      await this.#session.command("POST", "/frame", { id: null });
    }
    await this.#session.click(offset.x + centre.x, offset.y + centre.y);
  }

  async #elementId(selector) {
    const find = (path) => path.reduce(
      (root, part) => (root?.shadowRoot ?? root)?.querySelector(part), document,
    );
    const element = await this.#session.command("POST", "/execute/sync", {
      script: `return (${find})(arguments[0]);`,
      args: [selector],
    });
    const id = element?.["element-6066-11e4-a52e-4f735466cecf"];
    if (typeof id !== "string" || id.length === 0) {
      throw new Error(`No element for ${selector.join(" >> ")}`);
    }
    return id;
  }

  async #elementPath(selector) {
    return `/element/${encodeURIComponent(await this.#elementId(selector))}`;
  }

  async clickElement(selector) {
    await this.#session.command("POST", `${await this.#elementPath(selector)}/click`, {});
  }

  async pressEnter(selector) {
    await this.#session.command("POST", `${await this.#elementPath(selector)}/value`, { text: "\uE007" });
  }

  async pageErrors() {
    return this.evaluate(() => globalThis.luxPageErrors ?? []);
  }
}

export function pageErrorScript() {
  globalThis.luxPageErrors = [];
  addEventListener("error", (event) => globalThis.luxPageErrors.push(String(event.message)));
  addEventListener("unhandledrejection", (event) => globalThis.luxPageErrors.push(String(event.reason)));
}

function delay(milliseconds) {
  return new Promise((resolveDelay) => setTimeout(resolveDelay, milliseconds));
}
