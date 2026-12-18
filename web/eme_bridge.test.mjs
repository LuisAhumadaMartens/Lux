import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";

import { EmeBridge, EmeError, EmeErrorKind, InitDataSource, KeyIdsFromInitData } from "./eme_bridge.mjs";

const kidA = "a7e61c373e219033c21091fa607bf3b8";
const kidB = "00112233445566778899aabbccddeeff";

const fromHex = (text) => Uint8Array.from(text.match(/../g), (pair) => Number.parseInt(pair, 16));

const psshV1 = (...kids) => {
  const size = 32 + kids.length * 16 + 4;
  const bytes = new Uint8Array(size);
  const view = new DataView(bytes.buffer);
  view.setUint32(0, size);
  bytes.set([0x70, 0x73, 0x73, 0x68, 1, 0, 0, 0], 4);
  bytes.set(fromHex("1077efecc0b24d02ace33c1e52e2fb4b"), 12);
  view.setUint32(28, kids.length);
  kids.forEach((kid, index) => bytes.set(fromHex(kid), 32 + index * 16));
  view.setUint32(32 + kids.length * 16, 0);
  return bytes;
};

class FakeSession extends EventTarget {
  static count = 0;
  sessionId = "";
  keyStatuses = new Map();
  requests = [];
  updates = [];
  closed = false;

  async generateRequest(initDataType, initData) {
    FakeSession.count += 1;
    this.sessionId = `session-${FakeSession.count}`;
    this.requests.push({ initDataType, initData });
    queueMicrotask(() => {
      const event = new Event("message");
      event.messageType = "license-request";
      event.message = new Uint8Array([1, 2, 3]).buffer;
      this.dispatchEvent(event);
    });
  }

  async update(response) {
    this.updates.push(response);
  }

  SetStatuses(entries) {
    this.keyStatuses = new Map(entries.map(([kid, status]) => [fromHex(kid), status]));
    this.dispatchEvent(new Event("keystatuseschange"));
  }

  async close() {
    this.closed = true;
  }
}

class FakeMediaKeys {
  sessions = [];
  certificate;
  createSession(type) {
    assert.equal(type, "temporary");
    const session = new FakeSession();
    this.sessions.push(session);
    return session;
  }
  async setServerCertificate(certificate) {
    this.certificate = certificate;
  }
}

class FakeElement extends EventTarget {
  mediaKeys = null;
  async setMediaKeys(keys) {
    this.mediaKeys = keys;
  }
}

const browser = ({ supported = ["org.w3.clearkey"], secure = true, error, policy } = {}) => {
  const requested = [];
  return {
    requested,
    isSecureContext: secure,
    document: policy === undefined ? {} : { permissionsPolicy: { allowsFeature: () => policy } },
    navigator: {
      async requestMediaKeySystemAccess(keySystem, configurations) {
        requested.push({ keySystem, configurations });
        if (error) {
          throw error;
        }
        if (!supported.includes(keySystem)) {
          throw new DOMException("unsupported", "NotSupportedError");
        }
        return { keySystem, createMediaKeys: async () => new FakeMediaKeys() };
      },
    },
  };
};

const clearKey = [{ keySystem: "org.w3.clearkey", configurations: [{ initDataTypes: ["cenc", "keyids"] }] }];

const settle = () => new Promise((resolve) => setTimeout(resolve, 0));

const bridge = (overrides = {}) => {
  const element = overrides.element ?? new FakeElement();
  const licences = [];
  const statuses = [];
  const errors = [];
  const selections = [];
  const instance = new EmeBridge({
    element,
    api: overrides.api ?? browser(),
    keySystems: overrides.keySystems ?? clearKey,
    initDataSource: overrides.initDataSource,
    requestLicence: overrides.requestLicence ?? (async (request) => {
      licences.push(request);
      return new Uint8Array([9]).buffer;
    }),
    onKeyStatuses: (event) => statuses.push(event),
    onError: (error) => errors.push(error),
    onSelection: (selection) => selections.push(selection),
  });
  return { instance, element, licences, statuses, errors, selections };
};

test("reads key IDs from cenc pssh boxes and keyids JSON", () => {
  assert.deepEqual(KeyIdsFromInitData("cenc", psshV1(kidB, kidA)), [kidB, kidA].sort());
  const json = JSON.stringify({ kids: ["p-YcNz4hkDPCEJH6YHvzuA"] });
  assert.deepEqual(KeyIdsFromInitData("keyids", new TextEncoder().encode(json)), [kidA]);
  assert.deepEqual(KeyIdsFromInitData("webm", new Uint8Array([1])), []);
});

test("attaches the first available key system to the element", async () => {
  const api = browser({ supported: ["org.w3.clearkey"] });
  const { instance, element } = bridge({
    api,
    keySystems: [{ keySystem: "com.widevine.alpha", configurations: [] }, ...clearKey],
  });
  assert.equal(await instance.Attach(), "org.w3.clearkey");
  assert.deepEqual(api.requested.map(({ keySystem }) => keySystem), ["com.widevine.alpha", "org.w3.clearkey"]);
  assert.ok(element.mediaKeys instanceof FakeMediaKeys);
  assert.equal(instance.keySystem, "org.w3.clearkey");
});

test("runs the licence exchange for manifest init data", async () => {
  const { instance, element, licences } = bridge();
  await instance.Attach();
  const sessionId = await instance.AddManifestInitData("cenc", psshV1(kidA));
  await settle();
  const [session] = element.mediaKeys.sessions;
  assert.equal(sessionId, session.sessionId);
  assert.equal(licences.length, 1);
  assert.equal(licences[0].keySystem, "org.w3.clearkey");
  assert.equal(licences[0].messageType, "license-request");
  assert.equal(session.updates.length, 1);
});

test("reuses a session when the key IDs match across rotation", async () => {
  const { instance, element } = bridge();
  await instance.Attach();
  const first = await instance.AddManifestInitData("cenc", psshV1(kidA, kidB));
  const second = await instance.AddManifestInitData("cenc", psshV1(kidB, kidA));
  const third = await instance.AddManifestInitData("cenc", psshV1(kidB));
  assert.equal(first, second);
  assert.notEqual(first, third);
  assert.equal(element.mediaKeys.sessions.length, 2);
  assert.equal(instance.sessionCount, 2);
});

test("auto uses element encrypted events until manifest data arrives", async () => {
  const { instance, element } = bridge();
  await instance.Attach();
  const encrypted = (kid) => Object.assign(new Event("encrypted"), { initDataType: "cenc", initData: psshV1(kid) });
  element.dispatchEvent(encrypted(kidA));
  await settle();
  assert.equal(element.mediaKeys.sessions.length, 1);
  await instance.AddManifestInitData("cenc", psshV1(kidB));
  element.dispatchEvent(encrypted("ffeeddccbbaa99887766554433221100"));
  await settle();
  assert.equal(element.mediaKeys.sessions.length, 2);
});

test("the init data source setting selects one source", async () => {
  const manifestOnly = bridge({ initDataSource: InitDataSource.manifest });
  await manifestOnly.instance.Attach();
  manifestOnly.element.dispatchEvent(Object.assign(new Event("encrypted"), {
    initDataType: "cenc",
    initData: psshV1(kidA),
  }));
  await settle();
  assert.equal(manifestOnly.element.mediaKeys.sessions.length, 0);

  const elementOnly = bridge({ initDataSource: InitDataSource.mediaElement });
  await elementOnly.instance.Attach();
  assert.equal(await elementOnly.instance.AddManifestInitData("cenc", psshV1(kidA)), undefined);
  assert.equal(elementOnly.element.mediaKeys.sessions.length, 0);
  assert.throws(() => bridge({ initDataSource: "both" }), RangeError);
});

test("maps key statuses and fails on an expired key", async () => {
  const { instance, element, statuses, errors } = bridge();
  await instance.Attach();
  await instance.AddManifestInitData("cenc", psshV1(kidA, kidB));
  const [session] = element.mediaKeys.sessions;
  session.SetStatuses([[kidA, "usable"], [kidB, "output-restricted"]]);
  assert.deepEqual(statuses.at(-1).statuses, [
    { keyId: kidA, status: "usable" },
    { keyId: kidB, status: "output_restricted" },
  ]);
  assert.equal(errors.length, 0);
  session.SetStatuses([[kidA, "expired"]]);
  assert.equal(errors.length, 1);
  assert.equal(errors[0].kind, EmeErrorKind.keyExpired);
  assert.equal(errors[0].code, 5009);
});

test("answers renewal messages through the licence hook", async () => {
  const { instance, element, licences } = bridge();
  await instance.Attach();
  await instance.AddManifestInitData("cenc", psshV1(kidA));
  await settle();
  const [session] = element.mediaKeys.sessions;
  session.dispatchEvent(Object.assign(new Event("message"), {
    messageType: "license-renewal",
    message: new Uint8Array([4]).buffer,
  }));
  await settle();
  assert.deepEqual(licences.map(({ messageType }) => messageType), ["license-request", "license-renewal"]);
  assert.equal(session.updates.length, 2);
});

test("reports a failed licence request", async () => {
  const { instance, errors } = bridge({
    requestLicence: async () => {
      throw new Error("403");
    },
  });
  await instance.Attach();
  await instance.AddManifestInitData("cenc", psshV1(kidA));
  await settle();
  assert.equal(errors.length, 1);
  assert.equal(errors[0].kind, EmeErrorKind.licenceRequest);
  assert.equal(errors[0].code, 5006);
});

test("fails with documented errors outside a secure context or the permissions policy", async () => {
  await assert.rejects(bridge({ api: browser({ secure: false }) }).instance.Attach(),
    (error) => error instanceof EmeError && error.kind === EmeErrorKind.insecureContext && error.code === 5002);
  await assert.rejects(bridge({ api: browser({ error: new DOMException("blocked", "SecurityError") }) }).instance.Attach(),
    (error) => error.kind === EmeErrorKind.permissionsPolicy);
  await assert.rejects(bridge({ api: browser({ supported: [], policy: false }) }).instance.Attach(),
    (error) => error.kind === EmeErrorKind.permissionsPolicy);
  await assert.rejects(bridge({ api: browser({ supported: [] }) }).instance.Attach(),
    (error) => error.kind === EmeErrorKind.notSupported);
});

test("FairPlay needs a server certificate", async () => {
  const fps = [{ keySystem: "com.apple.fps", configurations: [{ initDataTypes: ["skd"] }] }];
  const api = browser({ supported: ["com.apple.fps"] });
  await assert.rejects(bridge({ api, keySystems: fps }).instance.Attach(),
    (error) => error.kind === EmeErrorKind.certificateRequired);
  const certificate = new Uint8Array([7]).buffer;
  const { instance, element } = bridge({ api, keySystems: [{ ...fps[0], serverCertificate: certificate }] });
  assert.equal(await instance.Attach(), "com.apple.fps");
  assert.equal(element.mediaKeys.certificate, certificate);
});

test("close releases sessions and detaches the media keys", async () => {
  const { instance, element } = bridge();
  await instance.Attach();
  await instance.AddManifestInitData("cenc", psshV1(kidA));
  const [session] = element.mediaKeys.sessions;
  await instance.Close();
  assert.equal(session.closed, true);
  assert.equal(element.mediaKeys, null);
  assert.equal(instance.sessionCount, 0);
  await assert.rejects(instance.AddManifestInitData("cenc", psshV1(kidB)),
    (error) => error.kind === EmeErrorKind.session);
});

const golden = (name) =>
  JSON.parse(readFileSync(new URL(`../test/umbra/drm/fixtures/${name}.golden.json`, import.meta.url), "utf8"));

const capabilitiesOf = (configuration) => [...configuration.videoCapabilities, ...configuration.audioCapabilities];

const platform = (levels, decodingInfo) => {
  const requested = [];
  const navigator = {
    async requestMediaKeySystemAccess(keySystem, configurations) {
      requested.push(keySystem);
      const offered = levels[keySystem];
      const configuration = offered && configurations.find((candidate) =>
        capabilitiesOf(candidate).every(({ robustness }) => offered.includes(robustness)));
      if (!configuration) {
        throw new DOMException("unsupported", "NotSupportedError");
      }
      return {
        keySystem,
        getConfiguration: () => structuredClone(configuration),
        createMediaKeys: async () => new FakeMediaKeys(),
      };
    },
  };
  if (decodingInfo) {
    navigator.mediaCapabilities = { decodingInfo };
  }
  return { requested, isSecureContext: true, document: {}, navigator };
};

const chromeWithoutHardware = { "com.widevine.alpha": ["", "SW_SECURE_CRYPTO", "SW_SECURE_DECODE"] };

test("a hardware request falls back as configured and reports the selected robustness", async () => {
  const api = platform(chromeWithoutHardware);
  const { instance, selections } = bridge({ api, keySystems: golden("multi_drm_hardware_all_with_fallback") });
  assert.equal(await instance.Attach(), "com.widevine.alpha");
  assert.deepEqual(api.requested, [
    "com.microsoft.playready.recommendation.3000",
    "com.microsoft.playready.recommendation",
    "com.widevine.alpha",
  ]);
  const expected = {
    keySystem: "com.widevine.alpha",
    label: "video:software_decode audio:software_crypto",
    videoRobustness: "SW_SECURE_DECODE",
    audioRobustness: "SW_SECURE_CRYPTO",
    encryptionScheme: "cenc",
  };
  assert.deepEqual({ ...instance.selection }, expected);
  assert.deepEqual(selections.map((selection) => ({ ...selection })), [expected]);

  const strict = platform(chromeWithoutHardware);
  await assert.rejects(bridge({ api: strict, keySystems: golden("multi_drm_hardware_all") }).instance.Attach(),
    (error) => error.kind === EmeErrorKind.notSupported);
  assert.deepEqual(strict.requested, ["com.widevine.alpha", "com.microsoft.playready.recommendation.3000"]);
});

test("PlayReady selects SL3000 where the hardware offers it and SL2000 otherwise", async () => {
  const keySystems = golden("multi_drm_hardware_all_with_fallback");
  const sl3000 = bridge({
    api: platform({
      "com.microsoft.playready.recommendation.3000": [""],
      "com.microsoft.playready.recommendation": [""],
    }),
    keySystems,
  });
  assert.equal(await sl3000.instance.Attach(), "com.microsoft.playready.recommendation.3000");
  assert.equal(sl3000.instance.selection.label, "video:hardware_all audio:software_crypto");

  const sl2000 = bridge({ api: platform({ "com.microsoft.playready.recommendation": [""] }), keySystems });
  assert.equal(await sl2000.instance.Attach(), "com.microsoft.playready.recommendation");
  assert.equal(sl2000.instance.selection.label, "video:software_decode audio:software_crypto");
});

test("the default configurations select the first key system the browser offers", async () => {
  const api = platform({ "com.microsoft.playready.recommendation": [""] });
  const { instance } = bridge({ api, keySystems: golden("multi_drm_defaults") });
  assert.equal(await instance.Attach(), "com.microsoft.playready.recommendation");
  assert.deepEqual({ ...instance.selection }, {
    keySystem: "com.microsoft.playready.recommendation",
    label: "video:none audio:none",
    videoRobustness: "",
    audioRobustness: "",
    encryptionScheme: "cenc",
  });
});

test("the page asks for each key system and configuration list once", async () => {
  const api = platform(chromeWithoutHardware);
  const keySystems = golden("multi_drm_hardware_all_with_fallback");
  await bridge({ api, keySystems }).instance.Attach();
  const second = bridge({ api, keySystems });
  assert.equal(await second.instance.Attach(), "com.widevine.alpha");
  assert.equal(second.instance.selection.videoRobustness, "SW_SECURE_DECODE");
  assert.equal(api.requested.length, 3);

  await bridge({ api, keySystems: golden("multi_drm_defaults") }).instance.Attach();
  assert.equal(api.requested.length, 4);
  assert.equal(platform(chromeWithoutHardware).requested.length, 0);
});

const candidates = [
  { id: "uhd", kind: "video", contentType: "video/mp4; codecs=\"avc1.640033\"", width: 3840, height: 2160,
    bitrate: 16000000, framerate: 30 },
  { id: "hd", kind: "video", contentType: "video/mp4; codecs=\"avc1.640028\"", width: 1920, height: 1080,
    bitrate: 6000000, framerate: 30 },
  { id: "audio", kind: "audio", contentType: "audio/mp4; codecs=\"mp4a.40.2\"", channels: "2", bitrate: 128000,
    samplerate: 48000 },
];

test("drops the representations the selected configuration cannot decode", async () => {
  const asked = [];
  const api = platform(chromeWithoutHardware, async (configuration) => {
    asked.push(configuration);
    const secure = configuration.keySystemConfiguration.video?.robustness?.startsWith("HW_") ?? true;
    return { supported: secure || (configuration.video?.height ?? 0) <= 1080 };
  });
  const { instance } = bridge({ api, keySystems: golden("multi_drm_hardware_all_with_fallback") });
  await instance.Attach();
  const decodable = await instance.FilterDecodable(candidates);
  assert.deepEqual(decodable.map(({ id }) => id), ["hd", "audio"]);
  assert.deepEqual(asked[0], {
    type: "media-source",
    video: { contentType: candidates[0].contentType, width: 3840, height: 2160, bitrate: 16000000, framerate: 30 },
    keySystemConfiguration: {
      keySystem: "com.widevine.alpha",
      initDataType: "cenc",
      distinctiveIdentifier: "required",
      persistentState: "not-allowed",
      sessionTypes: ["temporary"],
      video: { robustness: "SW_SECURE_DECODE", encryptionScheme: "cenc" },
    },
  });
  assert.deepEqual(asked[2].audio, { contentType: candidates[2].contentType, channels: "2", bitrate: 128000,
    samplerate: 48000 });
  assert.deepEqual(asked[2].keySystemConfiguration.audio, { robustness: "SW_SECURE_CRYPTO", encryptionScheme: "cenc" });
});

test("keeps every representation when the browser cannot answer", async () => {
  const keySystems = golden("multi_drm_defaults");
  const unanswered = bridge({ api: platform({ "com.widevine.alpha": [""] }), keySystems });
  assert.deepEqual(await unanswered.instance.FilterDecodable(candidates), candidates);
  await unanswered.instance.Attach();
  assert.deepEqual(await unanswered.instance.FilterDecodable(candidates), candidates);

  const rejecting = bridge({
    api: platform({ "com.widevine.alpha": [""] }, async () => {
      throw new TypeError("keySystemConfiguration is not supported");
    }),
    keySystems,
  });
  await rejecting.instance.Attach();
  assert.deepEqual(await rejecting.instance.FilterDecodable(candidates), candidates);
  await assert.rejects(rejecting.instance.FilterDecodable([{ kind: "text" }]), TypeError);
});
