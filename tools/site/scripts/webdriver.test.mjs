import assert from "node:assert/strict";
import { EventEmitter } from "node:events";
import { createServer } from "node:http";
import { after, before, test } from "node:test";

import { assertMsePlayback, describeMsePlayback, observeMsePlayback, waitForMseReadiness } from "./mse-conformance.mjs";
import {
  ReplaceableSession, WebDriverError, WebDriverPage, WebDriverSession, launchWebDriver, pageErrorScript, waitForWebDriver,
} from "./webdriver.mjs";

const requests = [];
let server;
let endpoint;
let behaviour;
let statusReplies;
let onStatusRequest;
const sessionFailures = [];

before(async () => {
  server = createServer(async (request, response) => {
    const chunks = [];
    for await (const chunk of request) {
      chunks.push(chunk);
    }
    const text = Buffer.concat(chunks).toString("utf8");
    const body = text === "" ? undefined : JSON.parse(text);
    requests.push({ method: request.method, path: request.url, body });
    const reply = (status, value) => response.writeHead(status, { "content-type": "application/json" })
      .end(JSON.stringify({ value }));
    if (request.url === "/status") {
      onStatusRequest?.();
      const next = statusReplies.shift();
      if (next) {
        reply(...next);
      }
      return;
    }
    if (request.method === "POST" && request.url === "/session" && sessionFailures.length > 0) {
      reply(...sessionFailures.shift());
      return;
    }
    if (request.method === "POST" && request.url === "/session") {
      response.writeHead(200, { "content-type": "application/json" }).end(JSON.stringify({
        value: { sessionId: "abc", capabilities: { browserName: "Safari", browserVersion: "26.0" } },
      }));
      return;
    }
    if (request.url === "/session/abc/execute/sync") {
      reply(200, new Function(body.script)(...body.args));
      return;
    }
    if (request.url === "/session/abc/execute/async") {
      const outcome = await new Promise((resolveOutcome) => {
        new Function(body.script)(...body.args, resolveOutcome);
      });
      reply(200, outcome);
      return;
    }
    if (request.url === "/session/abc/url" && behaviour === "silent") {
      return;
    }
    if (request.url === "/session/abc/url" && behaviour === "missing") {
      reply(404, { error: "no such window", message: "window closed" });
      return;
    }
    if (request.url === "/session/abc/source" && behaviour === "garbled") {
      response.writeHead(200).end("<html>");
      return;
    }
    reply(200, null);
  });
  await new Promise((resolveListen) => server.listen(0, "127.0.0.1", resolveListen));
  endpoint = `http://127.0.0.1:${server.address().port}`;
});

after(() => new Promise((resolveClose) => {
  server.close(resolveClose);
  server.closeAllConnections();
}));

async function open() {
  requests.length = 0;
  behaviour = undefined;
  const session = await WebDriverSession.create(endpoint, { browserName: "safari" });
  return { session, page: new WebDriverPage(session) };
}

test("a WebDriver command uses its configured deadline", async (context) => {
  const session = await WebDriverSession.create(endpoint, { browserName: "firefox" }, { commandTimeout: 25000 });
  const timeout = new DOMException("driver stopped answering", "TimeoutError");
  context.mock.method(AbortSignal, "timeout", (milliseconds) => {
    assert.equal(milliseconds, 25000);
    return AbortSignal.abort(timeout);
  });
  await assert.rejects(session.navigate("http://127.0.0.1/"), { name: "TimeoutError" });
});

test("driver readiness retries HTTP failures and successful replies that report busy", async () => {
  statusReplies = [
    [503, { error: "unavailable" }],
    [200, { ready: false, message: "still starting" }],
    [200, { ready: true }],
  ];
  const waited = [];
  await waitForWebDriver(endpoint, { sleep: async (milliseconds) => { waited.push(milliseconds); } });
  assert.deepEqual(waited, [250, 250]);
  assert.equal(statusReplies.length, 0);
});

test("driver readiness cancels an unanswered status request when the child exits", { timeout: 1500 }, async () => {
  statusReplies = [];
  const startup = new AbortController();
  const exited = new Error("driver exited");
  onStatusRequest = () => startup.abort(exited);
  try {
    await assert.rejects(waitForWebDriver(endpoint, { signal: startup.signal }), (error) => error === exited);
  } finally {
    onStatusRequest = undefined;
  }
});

function fakeDriver() {
  const driver = new EventEmitter();
  driver.signals = [];
  driver.kill = (signal) => driver.signals.push(signal);
  return driver;
}

function starter(...behaviours) {
  const drivers = [];
  return {
    drivers,
    async start() {
      const driver = fakeDriver();
      drivers.push(driver);
      behaviours.shift()?.(driver);
      return { driver, endpoint };
    },
  };
}

const exits = (driver) => {
  onStatusRequest = () => {
    onStatusRequest = undefined;
    driver.emit("exit", null, "SIGSEGV");
  };
};

test("driver launch returns the first driver that reports ready and leaves it running", async () => {
  statusReplies = [[200, { ready: true }]];
  const { drivers, start } = starter();
  const launched = await launchWebDriver(start, { attempts: 3 });
  assert.equal(launched.driver, drivers[0]);
  assert.equal(launched.endpoint, endpoint);
  assert.equal(drivers.length, 1);
  assert.deepEqual(drivers[0].signals, []);
  assert.equal(drivers[0].listenerCount("exit"), 0);
  assert.equal(drivers[0].listenerCount("error"), 0);
});

test("driver launch kills a driver that never becomes ready and starts another", { timeout: 5000 }, async () => {
  statusReplies = [];
  const failures = [];
  const { drivers, start } = starter(undefined, () => { statusReplies = [[200, { ready: true }]]; });
  const launched = await launchWebDriver(start, {
    attempts: 3,
    timeout: 100,
    onRetry: (attempt, error) => failures.push([attempt, error.message]),
  });
  assert.equal(launched.driver, drivers[1]);
  assert.deepEqual(drivers[0].signals, ["SIGKILL"]);
  assert.deepEqual(drivers[1].signals, []);
  assert.deepEqual(failures, [[1, "WebDriver did not become ready within 100 ms"]]);
});

test("driver launch replaces a driver that exits during startup", { timeout: 1500 }, async () => {
  statusReplies = [];
  const failures = [];
  const { drivers, start } = starter(exits, () => { statusReplies = [[200, { ready: true }]]; });
  const launched = await launchWebDriver(start, {
    attempts: 3,
    onRetry: (attempt, error) => failures.push([attempt, error.message]),
  });
  assert.equal(launched.driver, drivers[1]);
  assert.deepEqual(failures, [[1, "WebDriver exited with SIGSEGV"]]);
});

test("driver launch gives up after its last attempt and leaves no driver running", { timeout: 5000 }, async () => {
  statusReplies = [];
  const { drivers, start } = starter();
  let retries = 0;
  await assert.rejects(
    launchWebDriver(start, { attempts: 2, timeout: 100, onRetry: () => { retries += 1; } }),
    { message: "WebDriver did not become ready within 100 ms" });
  assert.equal(retries, 1);
  assert.deepEqual(drivers.map((driver) => driver.signals), [["SIGKILL"], ["SIGKILL"]]);
});

test("a session reports the browser the driver started", async () => {
  const { session } = await open();
  assert.equal(session.id, "abc");
  assert.equal(session.browserName, "Safari");
  assert.equal(session.browserVersion, "26.0");
  assert.deepEqual(requests[0].body, { capabilities: { alwaysMatch: { browserName: "safari" } } });
});

const notCreated = [500, { error: "session not created", message: "timed out waiting for RWIApplication" }];

test("session creation retries a timed-out startup and reports each failed attempt", async () => {
  requests.length = 0;
  sessionFailures.push(notCreated, notCreated);
  const failures = [];
  const session = await WebDriverSession.create(endpoint, { browserName: "safari" }, {
    attempts: 3,
    onRetry: (attempt, error) => failures.push([attempt, error.code]),
  });
  assert.equal(session.id, "abc");
  assert.deepEqual(failures, [[1, "session not created"], [2, "session not created"]]);
  assert.equal(requests.filter((entry) => entry.path === "/session").length, 3);
});

test("session creation gives up after its last attempt with the driver error", async () => {
  requests.length = 0;
  sessionFailures.push(notCreated, notCreated);
  let retries = 0;
  await assert.rejects(
    WebDriverSession.create(endpoint, { browserName: "safari" }, { attempts: 2, onRetry: () => { retries += 1; } }),
    (error) => error instanceof WebDriverError && error.code === "session not created");
  assert.equal(retries, 1);
  assert.equal(requests.filter((entry) => entry.path === "/session").length, 2);
});

test("session creation does not retry other driver errors", async () => {
  requests.length = 0;
  sessionFailures.push([400, { error: "invalid argument", message: "bad capabilities" }]);
  let retries = 0;
  await assert.rejects(
    WebDriverSession.create(endpoint, { browserName: "safari" }, { attempts: 3, onRetry: () => { retries += 1; } }),
    (error) => error.code === "invalid argument");
  assert.equal(retries, 0);
  assert.equal(requests.filter((entry) => entry.path === "/session").length, 1);
});

test("a failing command raises the driver error code and message", async () => {
  const { session } = await open();
  behaviour = "missing";
  await assert.rejects(session.navigate("http://127.0.0.1/"), (error) => {
    assert.ok(error instanceof WebDriverError);
    assert.equal(error.code, "no such window");
    assert.equal(error.status, 404);
    assert.match(error.message, /window closed/);
    return true;
  });
});

test("a response that is not JSON raises a driver error", async () => {
  const { session } = await open();
  behaviour = "garbled";
  await assert.rejects(session.source(), (error) => error instanceof WebDriverError && error.code === "invalid response");
});

test("evaluate runs a function with its argument and waits for promises", async () => {
  const { page } = await open();
  assert.equal(await page.evaluate(({ left, right }) => left + right, { left: 2, right: 3 }), 5);
  assert.equal(await page.evaluate(async (value) => value * 2, 21), 42);
  assert.equal(await page.evaluate(() => undefined), null);
  assert.deepEqual(await page.evaluate(() => ({ nested: [1, 2] })), { nested: [1, 2] });
  await assert.rejects(page.evaluate("globalThis"), TypeError);
});

test("evaluate rejects with the page error", async () => {
  const { page } = await open();
  await assert.rejects(page.evaluate(() => { throw new Error("boom"); }), /boom/);
  await assert.rejects(page.evaluate(async () => { throw new Error("late"); }), /late/);
  await assert.rejects(page.evaluate(() => {
    throw Object.assign(new Error("missing fixture"), { stack: "traceMsePlayback@http://127.0.0.1/:6:46" });
  }), /missing fixture\ntraceMsePlayback/);
});

test("evaluate reads and writes the page window from a separate script global", async (context) => {
  const { page } = await open();
  globalThis.window = { luxFixture: { source: "progressive.mp4" } };
  context.after(() => { delete globalThis.window; });
  assert.equal(await page.evaluate(() => globalThis.luxFixture.source), "progressive.mp4");
  await page.evaluate((events) => { globalThis.luxFixture.events = events; }, ["playing"]);
  assert.deepEqual(await page.evaluate(() => globalThis.luxFixture.events), ["playing"]);
  assert.equal(globalThis.luxFixture, undefined);
});

test("waitForFunction polls until the function is truthy", async () => {
  const { page } = await open();
  globalThis.luxPolls = 0;
  const waited = [];
  const value = await page.waitForFunction(() => ++globalThis.luxPolls >= 3 && "done", undefined, {
    sleep: async (milliseconds) => { waited.push(milliseconds); },
  });
  assert.equal(value, "done");
  assert.deepEqual(waited, [50, 50]);
  delete globalThis.luxPolls;
});

test("waitForFunction stops at its deadline", async () => {
  const { page } = await open();
  let clock = 0;
  await assert.rejects(page.waitForFunction(() => false, undefined, {
    timeout: 1000,
    now: () => clock,
    sleep: async (milliseconds) => { clock += milliseconds * 10; },
  }), /Timed out after 1000 ms/);
});

function mseFixture(context) {
  const video = Object.assign(new EventTarget(), { readyState: 0, error: null });
  const player = Object.assign(new EventTarget(), { error: null });
  globalThis.HTMLMediaElement = { HAVE_FUTURE_DATA: 3 };
  globalThis.fixture = { element: { videoElement: video }, player };
  context.after(() => {
    delete globalThis.HTMLMediaElement;
    delete globalThis.fixture;
  });
  return { video, player };
}

test("MSE readiness waits inside one WebDriver command", async (context) => {
  const { page } = await open();
  const { video } = mseFixture(context);
  const subscribe = video.addEventListener.bind(video);
  context.mock.method(video, "addEventListener", (type, listener, options) => {
    subscribe(type, listener, options);
    if (type === "canplay") {
      queueMicrotask(() => {
        video.readyState = 3;
        video.dispatchEvent(new Event("canplay"));
      });
    }
  });
  await page.evaluate(waitForMseReadiness, 15000);
  assert.equal(requests.filter(({ path }) => path.endsWith("/execute/async")).length, 1);
});

test("MSE readiness observes a player error during the wait", async (context) => {
  const { player } = mseFixture(context);
  const waiting = waitForMseReadiness(15000);
  player.error = new Error("fixture error");
  player.dispatchEvent(new Event("error"));
  await waiting;
});

test("MSE readiness accepts already buffered video", async (context) => {
  const { video } = mseFixture(context);
  video.readyState = 3;
  await waitForMseReadiness(15000);
});

test("MSE readiness rejects if reading the player state throws during the wait", async (context) => {
  const { player } = mseFixture(context);
  const failed = assert.rejects(waitForMseReadiness(15000), /player is closed/);
  Object.defineProperty(player, "error", {
    get() {
      throw new Error("player is closed");
    },
  });
  player.dispatchEvent(new Event("error"));
  await failed;
});

test("MSE readiness still fails when no media arrives before the page deadline", async (context) => {
  mseFixture(context);
  context.mock.timers.enable({ apis: ["setTimeout"] });
  const failed = assert.rejects(waitForMseReadiness(15000), /15000 ms.*readyState=0/);
  context.mock.timers.tick(15000);
  await failed;
});

test("an MSE playback timeout reports the element, player and event state", async (context) => {
  const { video, player } = mseFixture(context);
  const ranges = { length: 1, start: () => 0, end: () => 2 };
  Object.assign(video, { muted: false, paused: true, readyState: 3, currentTime: 0, buffered: ranges, played: ranges });
  Object.assign(player, { buffered: [{ start: 0, end: 2 }], readyState: 1, paused: true });
  Object.assign(globalThis.fixture, { errors: [], playbackEvents: [] });
  globalThis.playCalls = [];
  globalThis.mediaSources = [Object.assign(new EventTarget(), { readyState: "open", duration: 2 })];
  globalThis.sourceBuffers = [{ type: "audio/mp4", buffer: { updating: false, buffered: ranges } }];
  context.after(() => {
    delete globalThis.playCalls;
    delete globalThis.mediaSources;
    delete globalThis.sourceBuffers;
  });
  const page = {
    evaluate: async (inspect, argument) => inspect(argument),
    waitForFunction: async () => {
      video.dispatchEvent(new Event("waiting"));
      player.dispatchEvent(new Event("loadedmetadata"));
      throw new Error("Timeout 15000ms exceeded.");
    },
  };
  await assert.rejects(
    assertMsePlayback(page, { source: "/audio", video: false, audio: true }, context, { click: async () => {} }),
    (error) => {
      const [message, report] = error.message.split("\nPlayback state at the timeout: ");
      const state = JSON.parse(report);
      assert.equal(message, "Timeout 15000ms exceeded.");
      assert.equal(state.media.readyState, 3);
      assert.deepEqual(state.media.buffered, [[0, 2]]);
      assert.deepEqual(state.player.buffered, [[0, 2]]);
      assert.deepEqual(state.sources, [{ readyState: "open", duration: 2 }]);
      assert.deepEqual(state.sourceBuffers, [{ type: "audio/mp4", updating: false, buffered: [[0, 2]] }]);
      assert.match(state.trace.join("\n"), /media waiting media=0\.000\/3 player=1\/paused/);
      assert.match(state.trace.join("\n"), /player loadedmetadata /);
      assert.equal(error.cause.message, "Timeout 15000ms exceeded.");
      return true;
    });
});

test("an MSE timeout report lists each append with its size and duration", async (context) => {
  mseFixture(context);
  const ranges = { length: 0 };
  class Buffer extends EventTarget {
    updating = false;
    buffered = ranges;
    appendBuffer() {}
  }
  class Source extends EventTarget {
    readyState = "open";
    duration = 0;
    addSourceBuffer() {
      return new Buffer();
    }
  }
  const saved = ["MediaSource", "document", "HTMLMediaElement"].map((name) =>
    [name, Object.getOwnPropertyDescriptor(globalThis, name)]);
  context.after(() => {
    for (const [name, descriptor] of saved) {
      if (descriptor) {
        Object.defineProperty(globalThis, name, descriptor);
      } else {
        delete globalThis[name];
      }
    }
    delete globalThis.playCalls;
    delete globalThis.mediaSources;
    delete globalThis.sourceBuffers;
  });
  Object.assign(globalThis, {
    MediaSource: Source,
    document: new EventTarget(),
    HTMLMediaElement: class { play() {} },
  });
  observeMsePlayback();
  const buffer = new globalThis.MediaSource().addSourceBuffer("audio/mp4");
  let now = 100;
  context.mock.method(performance, "now", () => now);
  globalThis.fixture.mseTraceStart = 40;
  buffer.appendBuffer(new Uint8Array(554));
  now = 130;
  buffer.dispatchEvent(new Event("updateend"));
  for (let index = 0; index < 64; index += 1) {
    buffer.appendBuffer(new Uint8Array(496));
  }

  const [{ appends }] = describeMsePlayback().sourceBuffers;
  assert.equal(appends.count, 65);
  assert.equal(appends.bytes, 554 + (64 * 496));
  assert.equal(appends.recent.length, 64);
  assert.deepEqual(appends.recent[0], [90, 496, null]);
});

function fakeDocument(box) {
  const button = {
    "element-6066-11e4-a52e-4f735466cecf": "play/button",
    getBoundingClientRect: () => box,
  };
  const player = { shadowRoot: { querySelector: (selector) => (selector === "[data-control=play_pause]" ? button : null) } };
  return { querySelector: (selector) => (selector === "lux-player" ? player : null) };
}

test("clickCentre sends one trusted pointer click at the centre of a shadow element", async () => {
  const { page } = await open();
  globalThis.document = fakeDocument({ x: 100, y: 200, width: 41, height: 30 });
  try {
    await page.clickCentre(["lux-player", "[data-control=play_pause]"]);
  } finally {
    delete globalThis.document;
  }
  const action = requests.find(({ path }) => path === "/session/abc/actions");
  assert.deepEqual(action.body.actions[0].actions, [
    { type: "pointerMove", duration: 0, origin: "viewport", x: 121, y: 215 },
    { type: "pointerDown", button: 0 },
    { type: "pointerUp", button: 0 },
  ]);
});

test("clickCentre refuses a missing or empty element", async () => {
  const { page } = await open();
  globalThis.document = fakeDocument({ x: 0, y: 0, width: 0, height: 0 });
  try {
    await assert.rejects(page.clickCentre(["lux-player", "[data-control=play_pause]"]), /No visible element/);
    await assert.rejects(page.clickCentre(["lux-player", "[data-control=missing]"]), /No visible element/);
    await assert.rejects(page.clickCentre(["missing"]), /No visible element/);
  } finally {
    delete globalThis.document;
  }
  assert.ok(!requests.some(({ path }) => path === "/session/abc/actions"));
});

test("clickFrameCentre sends the click from the outer viewport", async () => {
  const { page } = await open();
  const frameReference = "element-6066-11e4-a52e-4f735466cecf";
  const frame = {
    [frameReference]: "bridge",
    clientLeft: 2,
    clientTop: 3,
    getBoundingClientRect: () => ({ left: 100, top: 200 }),
  };
  const button = { getBoundingClientRect: () => ({ left: 5, top: 6, width: 30, height: 20 }) };
  globalThis.document = {
    querySelector: (selector) => selector === "iframe" ? frame : selector === "button" ? button : null,
  };
  try {
    await page.clickFrameCentre(["iframe"], "button");
  } finally {
    delete globalThis.document;
  }
  const pointer = requests.filter(({ path }) => /\/(frame|actions)$/.test(path));
  assert.deepEqual(pointer.map(({ path }) => path), ["/session/abc/frame", "/session/abc/frame", "/session/abc/actions"]);
  assert.deepEqual(pointer[0].body, { id: { [frameReference]: "bridge" } });
  assert.deepEqual(pointer[1].body, { id: null });
  assert.deepEqual(pointer[2].body.actions[0].actions[0],
    { type: "pointerMove", duration: 0, origin: "viewport", x: 122, y: 219 });
});

test("pressEnter sends the WebDriver Enter key to a shadow element", async () => {
  const { page } = await open();
  globalThis.document = fakeDocument();
  try {
    await page.pressEnter(["lux-player", "[data-control=play_pause]"]);
    await assert.rejects(page.pressEnter(["lux-player", "[data-control=missing]"]), /No element/);
  } finally {
    delete globalThis.document;
  }
  assert.deepEqual(requests.filter(({ path }) => path.endsWith("/value")), [{
    method: "POST", path: "/session/abc/element/play%2Fbutton/value", body: { text: "\uE007" },
  }]);
});

test("clickElement leaves geometry to WebDriver when the shadow button can move", async () => {
  const { page } = await open();
  globalThis.document = fakeDocument();
  try {
    await page.clickElement(["lux-player", "[data-control=play_pause]"]);
    await assert.rejects(page.clickElement(["lux-player", "[data-control=missing]"]), /No element/);
  } finally {
    delete globalThis.document;
  }
  assert.deepEqual(requests.filter(({ path }) => path.endsWith("/click") || path.endsWith("/actions")), [{
    method: "POST", path: "/session/abc/element/play%2Fbutton/click", body: {},
  }]);
});

test("the error collector records script errors and unhandled rejections", async () => {
  const listeners = new Map();
  globalThis.addEventListener = (type, listener) => listeners.set(type, listener);
  try {
    pageErrorScript();
    listeners.get("error")({ message: "script failed" });
    listeners.get("unhandledrejection")({ reason: new Error("rejected") });
    const { page } = await open();
    assert.deepEqual(await page.pageErrors(), ["script failed", "Error: rejected"]);
  } finally {
    delete globalThis.addEventListener;
    delete globalThis.luxPageErrors;
  }
});

test("ending a session deletes it", async () => {
  const { session } = await open();
  await session.end();
  assert.deepEqual(requests.at(-1), { method: "DELETE", path: "/session/abc", body: undefined });
});

function replaceable(options) {
  requests.length = 0;
  behaviour = undefined;
  const opened = [];
  const lost = [];
  const sessions = new ReplaceableSession(async () => {
    behaviour = undefined;
    const driver = fakeDriver();
    const session = await WebDriverSession.create(endpoint, { browserName: "safari" });
    opened.push({ session, driver });
    return { session, driver };
  }, { onLost: (attempt, error) => lost.push([attempt, error.message]), ...options });
  return { sessions, opened, lost };
}

const ended = () => requests.filter(({ method }) => method === "DELETE").length;

test("a replaceable session opens once and keeps its session for later tasks", async () => {
  const { sessions, opened } = replaceable();
  const first = await sessions.run(async (session) => session);
  const second = await sessions.run(async (session) => session);
  assert.equal(first, second);
  assert.equal(opened.length, 1);
  await sessions.close();
  await sessions.close();
  assert.equal(ended(), 1);
  assert.deepEqual(opened[0].driver.signals, [undefined]);
});

test("closing a replaceable session invokes its process cleanup after ending the session", async () => {
  const calls = [];
  const sessions = new ReplaceableSession(async () => ({
    session: { end: async () => { calls.push("end"); } },
    stopDriver: () => { calls.push("stop"); },
  }));
  await sessions.start();
  await sessions.close();
  assert.deepEqual(calls, ["end", "stop"]);
});

test("a failure on a session that still responds is not repeated", async () => {
  const { sessions, opened, lost } = replaceable();
  let runs = 0;
  await assert.rejects(sessions.run(async () => {
    runs += 1;
    throw new Error("assertion failed");
  }), /assertion failed/);
  assert.equal(runs, 1);
  assert.equal(opened.length, 1);
  assert.deepEqual(lost, []);
  assert.equal(ended(), 0);
});

for (const [state, name] of [["missing", "has lost its window"], ["silent", "stops answering"]]) {
  test(`a task whose session ${name} is repeated once in a new one`, { timeout: 5000 }, async () => {
    const { sessions, opened, lost } = replaceable({ timeout: 100 });
    let runs = 0;
    const value = await sessions.run(async () => {
      runs += 1;
      if (runs === 1) {
        behaviour = state;
        throw new Error("driver lost");
      }
      return "played";
    });
    assert.equal(value, "played");
    assert.equal(opened.length, 2);
    assert.deepEqual(lost, [[1, "driver lost"]]);
    assert.deepEqual(opened.map(({ driver }) => driver.signals.length), [1, 0]);
  });
}

test("a session lost twice fails its task and the next task gets a new one", async () => {
  const { sessions, opened, lost } = replaceable();
  await assert.rejects(sessions.run(async () => {
    behaviour = "missing";
    throw new Error("lost again");
  }), /lost again/);
  assert.equal(opened.length, 2);
  assert.equal(lost.length, 1);
  assert.deepEqual(opened.map(({ driver }) => driver.signals.length), [1, 1]);
  assert.equal(await sessions.run(async () => "played"), "played");
  assert.equal(opened.length, 3);
});

test("a session that could not be opened is tried again by the next task", async () => {
  let attempts = 0;
  const sessions = new ReplaceableSession(async () => {
    attempts += 1;
    if (attempts === 1) {
      throw new Error("no driver");
    }
    return { session: {} };
  });
  await assert.rejects(sessions.run(async () => "played"), /no driver/);
  assert.equal(await sessions.run(async () => "played"), "played");
  assert.equal(attempts, 2);
});
