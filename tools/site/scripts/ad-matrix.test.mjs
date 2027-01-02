import assert from "node:assert/strict";
import { mkdtemp, readFile, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";

import {
  AD_HOST, applicable, browsers, omidClient, omidScript, profiles, resultReport, scenarios, thrownByImaSdk,
  vast, vastPod, vmap, writeReport,
} from "./ad-matrix.mjs";

const ad = { id: "preroll", media: "http://127.0.0.1/ad.webm", type: "video/webm", duration: 8, skipAfter: 2 };

test("a pre-roll response carries the skip offset, the click-through and its beacons", () => {
  const response = vast(ad);
  assert.match(response, /<Linear skipoffset="00:00:02">/);
  assert.match(response, /<Duration>00:00:08<\/Duration>/);
  assert.match(response, /type="video\/webm"/);
  assert.ok(response.includes(`<ClickThrough><![CDATA[${AD_HOST}/landing]]></ClickThrough>`));
  assert.ok(response.includes(`${AD_HOST}/beacon/preroll/skip`));
});

test("a pre-roll can serve click-through and tracking from the local fixture server", () => {
  const origin = "http://127.0.0.1:8080";
  const response = vast(ad, origin);
  assert.ok(response.includes(`${origin}/landing`));
  for (const event of ["impression", "start", "complete", "skip", "click"]) {
    assert.ok(response.includes(`${origin}/beacon/preroll/${event}`));
  }
});

test("a pod numbers its ads in order", () => {
  const response = vastPod([{ ...ad, id: "first" }, { ...ad, id: "second" }]);
  assert.deepEqual([...response.matchAll(/<Ad id="(\w+)" sequence="(\d+)">/g)].map(([, id, position]) => [id, position]),
    [["first", "1"], ["second", "2"]]);
  assert.equal(response.match(/<VAST /g).length, 1);
});

test("only an ad with a verification script declares one, in VAST 4.1", () => {
  const script = "http://127.0.0.1:8080/omid.js";
  const response = vast({ ...ad, verificationScript: script });
  assert.match(response, /<VAST version="4.1">/);
  assert.ok(response.includes(`<JavaScriptResource apiFramework="omid" browserOptional="true"><![CDATA[${script}]]>`));
  assert.match(vast(ad), /<VAST version="3.0">/);
  assert.ok(!vast(ad).includes("AdVerifications"));
});

const sessionUrl = "http://127.0.0.1:8080/omid-session";

function runVerificationScript(serviceWindow) {
  const images = [];
  let listener;
  const window = {
    omidVerificationProperties: { injectionId: "7", serviceWindow },
    addEventListener: (type, added) => {
      listener = added;
    },
  };
  class Image {
    set src(value) {
      images.push(value);
    }
  }
  omidClient(window, Image, sessionUrl);
  return { images, post: (data) => listener({ data }) };
}

const sessionStart = (accessMode) => ({ type: "sessionStart", data: { context: { accessMode } } });

test("a sandboxed verification script asks by message for the access mode of the session", () => {
  const sent = [];
  const run = runVerificationScript({
    postMessage: (message) => sent.push(message),
    get omid() {
      throw new Error("cross-origin");
    },
  });
  assert.equal(sent.length, 1);
  assert.equal(sent[0].omid_message_method, "VerificationService.addSessionListener");
  assert.equal(sent[0].omid_message_version, "1.0");
  assert.deepEqual(JSON.parse(sent[0].omid_message_args), ["lux-matrix", "7"]);
  const reply = (guid, event) => run.post({ omid_message_guid: guid, omid_message_args: JSON.stringify([event]) });
  reply("another", sessionStart("full"));
  reply(sent[0].omid_message_guid, { type: "sessionFinish" });
  reply(sent[0].omid_message_guid, sessionStart("limited"));
  run.post(null);
  assert.deepEqual(run.images, [`${sessionUrl}?accessMode=limited`]);
});

test("a same-origin verification script uses the direct channel, which carries objects", () => {
  const sent = [];
  const channel = { handleExportedMessage: (message, client) => sent.push({ message, client }) };
  const run = runVerificationScript({ omid: { v1_VerificationServiceCommunication: channel } });
  assert.equal(sent.length, 1);
  const [{ message, client }] = sent;
  assert.equal(message.omid_message_version, "1.3.0");
  assert.deepEqual(message.omid_message_args, ["lux-matrix", "7"]);
  client.handleExportedMessage({ omid_message_guid: message.omid_message_guid, omid_message_args: [sessionStart("full")] });
  assert.deepEqual(run.images, [`${sessionUrl}?accessMode=full`]);
});

test("a playlist places each break at its offset", () => {
  const response = vmap([
    { offset: 3, ad: { ...ad, id: "midroll", skipAfter: undefined } },
    { offset: "end", ad: { ...ad, id: "postroll" } },
  ]);
  assert.match(response, /timeOffset="00:00:03.000" breakType="linear" breakId="midroll"/);
  assert.match(response, /timeOffset="end" breakType="linear" breakId="postroll"/);
  assert.equal(response.match(/skipoffset/g).length, 1);
});

test("a playlist can send tracking for each break to the local fixture server", () => {
  const origin = "http://127.0.0.1:8080";
  const response = vmap([
    { offset: 3, ad: { ...ad, id: "midroll" } },
    { offset: "end", ad: { ...ad, id: "postroll" } },
  ], origin);
  for (const id of ["midroll", "postroll"]) {
    assert.ok(response.includes(`${origin}/beacon/${id}/complete`));
  }
  assert.ok(!response.includes(AD_HOST));
});

test("touch profiles leave out the keyboard scenarios", () => {
  for (const [name, { touch }] of Object.entries(profiles)) {
    assert.equal(applicable("keyboard", name), !touch, name);
    assert.equal(applicable("remote", name), !touch, name);
    assert.equal(applicable("shortcut", name), !touch, name);
    assert.equal(applicable("skip", name), true, name);
  }
});

test("only an error thrown by the IMA SDK itself is set aside", () => {
  const sdk = "at unknown (https://imasdk.googleapis.com/js/sdkloader/ima3.js:662:397)";
  const lux = "at start (http://127.0.0.1:8000/web/lux_ima_ads.mjs:1:1)";
  assert.equal(thrownByImaSdk(`TypeError: Illegal constructor\n    ${sdk}\n    ${lux}`), true);
  assert.equal(thrownByImaSdk(`TypeError: no\n    ${lux}\n    ${sdk}`), false);
  assert.equal(thrownByImaSdk("TypeError: https://imasdk.googleapis.com/ failed"), false);
  assert.equal(thrownByImaSdk(undefined), false);
  assert.equal(thrownByImaSdk("TypeError: no\n    at https://imasdk.googleapis.com/js/sdkloader/ima3.js:1:2"), true);
  for (const script of [
    "https://evil.example/?from=https://imasdk.googleapis.com/ima3.js",
    "https://evil.example/https://imasdk.googleapis.com/ima3.js",
    "https://imasdk.googleapis.com.evil.example/ima3.js",
    "http://imasdk.googleapis.com/ima3.js",
  ]) {
    assert.equal(thrownByImaSdk(`TypeError: no\n    at run (${script}:1:2)`), false, script);
  }
});

test("every browser names its media and profiles", () => {
  for (const [name, { media, profiles: names }] of Object.entries(browsers)) {
    assert.ok(names.every((profile) => Object.hasOwn(profiles, profile)), name);
    for (const key of ["content", "ad", "shortAd", "adType"]) {
      assert.equal(typeof media[key], "string", `${name} ${key}`);
    }
  }
});

test("a report lists every applicable scenario and marks the ones that did not run", async () => {
  const report = resultReport({
    browser: "webkit", version: "27.2", platform: "linux",
    environment: { GITHUB_SHA: "a".repeat(40), GITHUB_RUN_ID: "12", GITHUB_RUN_ATTEMPT: "1" },
    results: new Map([["desktop/skip", "passed"]]),
  });
  const expected = browsers.webkit.profiles.flatMap((profile) => scenarios.filter(({ id }) => applicable(id, profile))
    .map(({ id }) => `${profile}/${id}`));
  assert.deepEqual(report.results.map(({ profile, scenario }) => `${profile}/${scenario}`), expected);
  assert.equal(report.results.find(({ profile, scenario }) => profile === "desktop" && scenario === "skip").status, "passed");
  assert.equal(report.results.filter(({ status }) => status === "not-run").length, expected.length - 1);
  const directory = await mkdtemp(join(tmpdir(), "lux-ad-matrix-"));
  try {
    await writeReport(join(directory, "nested"), report);
    assert.deepEqual(JSON.parse(await readFile(join(directory, "nested", "webkit.json"), "utf8")), report);
  } finally {
    await rm(directory, { recursive: true, force: true });
  }
});

test("the served verification script is the client run against the given session address", () => {
  const script = omidScript(sessionUrl);
  assert.ok(script.startsWith("(function omidClient(window, Image, sessionUrl)"));
  assert.ok(script.endsWith(`)(window, Image, "${sessionUrl}");`));
});
