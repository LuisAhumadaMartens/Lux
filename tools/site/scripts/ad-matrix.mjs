import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";

export const AD_HOST = "https://ads.lux.test";

export const scenarios = Object.freeze([
  Object.freeze({ id: "skip", title: "Skip a pre-roll and resume the content" }),
  Object.freeze({ id: "learn-more", title: "Open Learn more and keep the break usable" }),
  Object.freeze({ id: "fullscreen", title: "Skip in fullscreen and return to the page" }),
  Object.freeze({ id: "keyboard", title: "Start and skip a pre-roll by keyboard" }),
  Object.freeze({ id: "remote", title: "Reach Skip with a TV remote's Enter and arrow keys" }),
  Object.freeze({ id: "shortcut", title: "Keep the content paused when k is pressed during a break" }),
  Object.freeze({ id: "controls", title: "Pause, mute and use fullscreen from the player during a break" }),
  Object.freeze({ id: "breaks", title: "Resume after a mid-roll and finish after a post-roll" }),
  Object.freeze({ id: "pod", title: "Keep the ad clear at every position of a pod" }),
  Object.freeze({ id: "resize", title: "Resize the ad within one frame of the player" }),
  Object.freeze({ id: "omid", title: "Pass the OMID access mode to verification scripts" }),
  Object.freeze({ id: "canary", title: "Detect an overlay that masks the ad" }),
]);

export const profiles = Object.freeze({
  desktop: Object.freeze({ touch: false, context: Object.freeze({ viewport: Object.freeze({ width: 900, height: 700 }) }) }),
  iphone: Object.freeze({ touch: true, device: "iphone" }),
  android: Object.freeze({ touch: true, device: "android" }),
});

const openCodecs = Object.freeze({
  content: "/content/master.m3u8", longContent: "/long-content.mp4", ad: "/ad.webm", shortAd: "/short-ad.webm", adType: "video/webm",
});
const h264 = Object.freeze({
  content: "/content.mp4", longContent: "/long-content-h264.mp4", ad: "/ad.mp4", shortAd: "/short-ad.mp4", adType: "video/mp4",
});

export const browsers = Object.freeze({
  chromium: Object.freeze({ engine: "chromium", profiles: Object.freeze(["desktop", "android"]), media: openCodecs }),
  chrome: Object.freeze({ engine: "chromium", channel: "chrome", profiles: Object.freeze(["desktop", "android"]), media: openCodecs }),
  msedge: Object.freeze({ engine: "chromium", channel: "msedge", profiles: Object.freeze(["desktop"]), media: openCodecs }),
  firefox: Object.freeze({ engine: "firefox", profiles: Object.freeze(["desktop"]), media: openCodecs }),
  webkit: Object.freeze({ engine: "webkit", profiles: Object.freeze(["desktop", "iphone"]), media: h264 }),
});

const keyboardScenarios = Object.freeze(["keyboard", "remote", "shortcut"]);

export function applicable(scenario, profile) {
  return !keyboardScenarios.includes(scenario) || !profiles[profile].touch;
}

function clock(seconds) {
  const whole = Math.trunc(seconds);
  const pad = (value) => String(value).padStart(2, "0");
  return `${pad(Math.trunc(whole / 3600))}:${pad(Math.trunc(whole / 60) % 60)}:${pad(whole % 60)}`;
}

const sampleTags = "https://pubads.g.doubleclick.net/gampad/ads?iu=%2F21775744923%2Fexternal%2F";
const sampleVast = "&sz=640x480&ciu_szs=300x250%2C728x90&gdfp_req=1&output=vast&unviewed_position_start=1&env=vp&correlator=";

export const liveTags = Object.freeze([
  Object.freeze({
    id: "skippable", title: "Skip a live pre-roll and resume the content", breaks: 1, skips: true,
    url: `${sampleTags}single_preroll_skippable${sampleVast}`,
  }),
  Object.freeze({
    id: "linear", title: "Play a live single linear pre-roll and resume the content", breaks: 1,
    url: `${sampleTags}single_ad_samples&cust_params=sample_ct%3Dlinear${sampleVast}`,
  }),
  Object.freeze({
    id: "wrapper", title: "Follow a live wrapper pre-roll and resume the content", breaks: 1,
    url: `${sampleTags}single_ad_samples&cust_params=sample_ct%3Dredirectlinear${sampleVast}`,
  }),
  Object.freeze({
    id: "vmap", title: "Play the live VMAP pre-roll, mid-roll pod and post-roll", breaks: 3, pods: true, longContent: true,
    url: `${sampleTags}vmap_ad_samples&sz=640x480&cust_params=sample_ar%3Dpremidpostpod&ciu_szs=300x250&gdfp_req=1&ad_rule=1`
      + "&output=vmap&unviewed_position_start=1&env=vp&cmsid=496&vid=short_onecue&correlator=",
  }),
]);

function verification(script) {
  return script === undefined ? "" : "<AdVerifications><Verification vendor=\"lux-matrix\">"
    + `<JavaScriptResource apiFramework="omid" browserOptional="true"><![CDATA[${script}]]></JavaScriptResource>`
    + "</Verification></AdVerifications>";
}

const beaconFor = (id, origin = AD_HOST) => (name) => `<![CDATA[${origin}/beacon/${id}/${name}]]>`;

const trackingFor = (beacon) => ["start", "complete", "skip"]
  .map((name) => `<Tracking event="${name}">${beacon(name)}</Tracking>`).join("");

function inlineAd({ id, media, type, duration, skipAfter, sequence, verificationScript }, origin = AD_HOST) {
  const skip = skipAfter === undefined ? "" : ` skipoffset="${clock(skipAfter)}"`;
  const beacon = beaconFor(id, origin);
  const position = sequence === undefined ? "" : ` sequence="${sequence}"`;
  return `<Ad id="${id}"${position}><InLine><AdSystem>Lux</AdSystem><AdTitle>Lux ad matrix</AdTitle>`
    + `<Impression>${beacon("impression")}</Impression>${verification(verificationScript)}<Creatives><Creative><Linear${skip}>`
    + `<Duration>${clock(duration)}</Duration><TrackingEvents>${trackingFor(beacon)}</TrackingEvents>`
    + `<VideoClicks><ClickThrough><![CDATA[${origin}/landing]]></ClickThrough><ClickTracking>${beacon("click")}</ClickTracking></VideoClicks>`
    + `<MediaFiles><MediaFile delivery="progressive" type="${type}" width="640" height="360"><![CDATA[${media}]]></MediaFile></MediaFiles>`
    + "</Linear></Creative></Creatives></InLine></Ad>";
}

const vastDocument = (version, ads) => `<?xml version="1.0" encoding="UTF-8"?><VAST version="${version}">${ads}</VAST>`;

export function vast(ad, origin) {
  return vastDocument(ad.verificationScript === undefined ? "3.0" : "4.1", inlineAd(ad, origin));
}

export function vastPod(ads) {
  return vastDocument("3.0", ads.map((ad, index) => inlineAd({ ...ad, sequence: index + 1 })).join(""));
}

export function vastWrapper({ id, adTagUrl }) {
  const beacon = beaconFor(id);
  return vastDocument("3.0", `<Ad id="${id}"><Wrapper><AdSystem>Lux</AdSystem><VASTAdTagURI><![CDATA[${adTagUrl}]]></VASTAdTagURI>`
    + `<Impression>${beacon("impression")}</Impression><Creatives><Creative><Linear>`
    + `<TrackingEvents>${trackingFor(beacon)}</TrackingEvents></Linear></Creative></Creatives></Wrapper></Ad>`);
}

export function omidClient(window, Image, sessionUrl) {
  var properties = window.omidVerificationProperties;
  var id = "lux-matrix-session";
  var direct = null;
  try {
    direct = properties.serviceWindow.omid.v1_VerificationServiceCommunication || null;
  } catch (error) {
    direct = null;
  }
  function receive(reply) {
    if (!reply || reply.omid_message_guid !== id) {
      return;
    }
    var values = reply.omid_message_args;
    var event = (typeof values === "string" ? JSON.parse(values) : values)[0];
    if (event && event.type === "sessionStart") {
      new Image().src = sessionUrl + "?accessMode=" + encodeURIComponent(event.data.context.accessMode);
    }
  }
  var values = ["lux-matrix", properties.injectionId];
  var message = {
    omid_message_guid: id,
    omid_message_method: "VerificationService.addSessionListener",
    omid_message_version: direct ? "1.3.0" : "1.0",
    omid_message_args: direct ? values : JSON.stringify(values),
  };
  if (direct) {
    direct.handleExportedMessage(message, { handleExportedMessage: receive });
  } else {
    window.addEventListener("message", function (event) {
      receive(event.data);
    });
    properties.serviceWindow.postMessage(message, "*");
  }
}

export function omidScript(sessionUrl) {
  return `(${omidClient})(window, Image, ${JSON.stringify(sessionUrl)});`;
}

export function vmap(breaks, origin) {
  const entries = breaks.map(({ offset, ad }) => `<vmap:AdBreak timeOffset="${offset === "end" ? "end" : `${clock(offset)}.000`}" breakType="linear" breakId="${ad.id}">`
    + `<vmap:AdSource id="${ad.id}" allowMultipleAds="false" followRedirects="true"><vmap:VASTAdData>`
    + `<VAST version="3.0">${inlineAd(ad, origin)}</VAST>`
    + "</vmap:VASTAdData></vmap:AdSource></vmap:AdBreak>").join("");
  return `<?xml version="1.0" encoding="UTF-8"?><vmap:VMAP xmlns:vmap="http://www.iab.net/videosuite/vmap" version="1.0">${entries}</vmap:VMAP>`;
}

const imaSdkOrigin = "https://imasdk.googleapis.com";

export function thrownByImaSdk(stack) {
  const top = String(stack).split("\n").map((line) => line.trim()).find((line) => line.startsWith("at "));
  const script = top?.match(/(?:^at |\()(https?:\/\/[^\s()]+):\d+:\d+\)?$/)?.[1];
  return script !== undefined && URL.canParse(script) && new URL(script).origin === imaSdkOrigin;
}

export function resultReport({ browser, version, platform, environment, results }) {
  return {
    schema: 1,
    browser,
    version,
    platform,
    commit: environment.GITHUB_SHA ?? null,
    runId: environment.GITHUB_RUN_ID ?? null,
    runAttempt: environment.GITHUB_RUN_ATTEMPT ?? null,
    results: browsers[browser].profiles.flatMap((profile) => scenarios
      .filter(({ id }) => applicable(id, profile))
      .map(({ id }) => ({ profile, scenario: id, status: results.get(`${profile}/${id}`) ?? "not-run" }))),
  };
}

export async function writeReport(directory, report) {
  await mkdir(directory, { recursive: true });
  await writeFile(join(directory, `${report.browser}.json`), `${JSON.stringify(report, null, 2)}\n`);
}
