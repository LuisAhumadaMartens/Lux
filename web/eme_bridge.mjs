export const EmeErrorKind = Object.freeze({
  insecureContext: "insecure_context",
  permissionsPolicy: "permissions_policy",
  notSupported: "not_supported",
  certificateRequired: "certificate_required",
  licenceRequest: "licence_request",
  session: "session",
  keyExpired: "key_expired",
  keyInternal: "key_internal_error",
});

export const InitDataSource = Object.freeze({
  auto: "auto",
  manifest: "manifest",
  mediaElement: "media_element",
});

export const errorCodes = Object.freeze({
  [EmeErrorKind.insecureContext]: 5002,
  [EmeErrorKind.permissionsPolicy]: 5002,
  [EmeErrorKind.notSupported]: 5002,
  [EmeErrorKind.certificateRequired]: 5002,
  [EmeErrorKind.licenceRequest]: 5006,
  [EmeErrorKind.session]: 5005,
  [EmeErrorKind.keyExpired]: 5009,
  [EmeErrorKind.keyInternal]: 5005,
});

export class EmeError extends Error {
  constructor(kind, message, cause) {
    super(message, cause === undefined ? undefined : { cause });
    this.name = "EmeError";
    this.kind = kind;
    this.code = errorCodes[kind];
  }
}

const initDataSources = new Set(Object.values(InitDataSource));
const fairPlay = (keySystem) => keySystem.startsWith("com.apple.fps");

const toBytes = (data) => {
  if (data instanceof Uint8Array) {
    return data;
  }
  if (ArrayBuffer.isView(data)) {
    return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
  }
  if (data instanceof ArrayBuffer) {
    return new Uint8Array(data);
  }
  throw new TypeError("Init data must be an ArrayBuffer or a view");
};

const hex = (data) => Array.from(toBytes(data), (byte) => byte.toString(16).padStart(2, "0")).join("");

const readUint32 = (bytes, offset) =>
  ((bytes[offset] << 24) | (bytes[offset + 1] << 16) | (bytes[offset + 2] << 8) | bytes[offset + 3]) >>> 0;

export function KeyIdsFromInitData(initDataType, initData) {
  const bytes = toBytes(initData);
  if (initDataType === "keyids") {
    try {
      const parsed = JSON.parse(new TextDecoder().decode(bytes));
      if (!Array.isArray(parsed.kids)) {
        return [];
      }
      return parsed.kids.map((kid) => {
        const base64 = kid.replaceAll("-", "+").replaceAll("_", "/");
        return hex(Uint8Array.from(atob(base64.padEnd(Math.ceil(base64.length / 4) * 4, "=")),
          (character) => character.charCodeAt(0)));
      }).sort();
    } catch {
      return [];
    }
  }
  if (initDataType !== "cenc") {
    return [];
  }
  const ids = new Set();
  let offset = 0;
  while (offset + 32 <= bytes.length) {
    const size = readUint32(bytes, offset);
    const type = String.fromCharCode(...bytes.subarray(offset + 4, offset + 8));
    if (size < 32 || offset + size > bytes.length || type !== "pssh") {
      break;
    }
    if (bytes[offset + 8] >= 1) {
      const count = readUint32(bytes, offset + 28);
      for (let index = 0; index < count && offset + 32 + (index + 1) * 16 <= offset + size; index += 1) {
        ids.add(hex(bytes.subarray(offset + 32 + index * 16, offset + 48 + index * 16)));
      }
    }
    offset += size;
  }
  return [...ids].sort();
}

const statusNames = Object.freeze({
  usable: "usable",
  expired: "expired",
  released: "released",
  "output-restricted": "output_restricted",
  "output-downscaled": "output_downscaled",
  "status-pending": "status_pending",
  "internal-error": "internal_error",
  "usable-in-future": "usable_in_future",
});

export class EmeBridge {
  #element;
  #api;
  #keySystems;
  #requestLicence;
  #initDataSource;
  #onKeyStatuses;
  #onError;
  #access;
  #mediaKeys;
  #entry;
  #sessions = new Map();
  #manifestSeen = false;
  #closed = false;
  #listener;

  constructor({ element, api = globalThis, keySystems, requestLicence, initDataSource = InitDataSource.auto,
    onKeyStatuses = () => {}, onError = () => {} }) {
    if (!element || typeof element.addEventListener !== "function") {
      throw new TypeError("A media element is required");
    }
    if (!Array.isArray(keySystems) || keySystems.length === 0) {
      throw new TypeError("At least one key system is required");
    }
    if (typeof requestLicence !== "function") {
      throw new TypeError("A licence request function is required");
    }
    if (!initDataSources.has(initDataSource)) {
      throw new RangeError(`Unknown init data source ${initDataSource}`);
    }
    this.#element = element;
    this.#api = api;
    this.#keySystems = keySystems;
    this.#requestLicence = requestLicence;
    this.#initDataSource = initDataSource;
    this.#onKeyStatuses = onKeyStatuses;
    this.#onError = onError;
  }

  get keySystem() {
    return this.#access?.keySystem;
  }

  get sessionCount() {
    return this.#sessions.size;
  }

  async Attach() {
    if (this.#api.isSecureContext === false) {
      throw new EmeError(EmeErrorKind.insecureContext, "Encrypted Media Extensions need a secure context");
    }
    const request = this.#api.navigator?.requestMediaKeySystemAccess;
    if (typeof request !== "function") {
      throw new EmeError(EmeErrorKind.notSupported, "This browser has no Encrypted Media Extensions");
    }
    let lastError;
    for (const entry of this.#keySystems) {
      try {
        this.#access = await request.call(this.#api.navigator, entry.keySystem, entry.configurations);
        this.#entry = entry;
        break;
      } catch (error) {
        lastError = error;
      }
    }
    if (!this.#access) {
      if (lastError?.name === "SecurityError" || this.#policyBlocks()) {
        throw new EmeError(EmeErrorKind.permissionsPolicy,
          "The encrypted-media permissions policy is not granted to this document", lastError);
      }
      throw new EmeError(EmeErrorKind.notSupported, "No requested key system is available", lastError);
    }
    const entry = this.#entry;
    try {
      this.#mediaKeys = await this.#access.createMediaKeys();
      if (entry.serverCertificate) {
        await this.#mediaKeys.setServerCertificate(entry.serverCertificate);
      } else if (fairPlay(this.#access.keySystem)) {
        throw new EmeError(EmeErrorKind.certificateRequired, "FairPlay needs a server certificate");
      }
      await this.#element.setMediaKeys(this.#mediaKeys);
    } catch (error) {
      throw error instanceof EmeError
        ? error
        : new EmeError(EmeErrorKind.session, "The media keys could not be attached", error);
    }
    if (this.#initDataSource !== InitDataSource.manifest) {
      this.#listener = (event) => {
        if (this.#initDataSource === InitDataSource.auto && this.#manifestSeen) {
          return;
        }
        if (event.initData) {
          this.#Open(event.initDataType, event.initData).catch((error) => this.#onError(error));
        }
      };
      this.#element.addEventListener("encrypted", this.#listener);
    }
    return this.#access.keySystem;
  }

  async AddManifestInitData(initDataType, initData) {
    if (this.#initDataSource === InitDataSource.mediaElement) {
      return undefined;
    }
    this.#manifestSeen = true;
    return this.#Open(initDataType, initData);
  }

  async #Open(initDataType, initData) {
    if (!this.#mediaKeys || this.#closed) {
      throw new EmeError(EmeErrorKind.session, "The media keys are not attached");
    }
    const keyIds = KeyIdsFromInitData(initDataType, initData);
    const identity = keyIds.length > 0 ? `keys:${keyIds.join(",")}` : `data:${initDataType}:${hex(initData)}`;
    const existing = this.#sessions.get(identity);
    if (existing) {
      return existing.sessionId;
    }
    return this.#Create(identity, initDataType, initData);
  }

  async #Create(identity, initDataType, initData) {
    const session = this.#mediaKeys.createSession("temporary");
    session.addEventListener("message", (event) => {
      this.#OnMessage(session, event).catch((error) => this.#onError(error));
    });
    session.addEventListener("keystatuseschange", () => this.#OnKeyStatuses(session));
    this.#sessions.set(identity, session);
    try {
      await session.generateRequest(initDataType, initData);
    } catch (error) {
      this.#sessions.delete(identity);
      throw new EmeError(EmeErrorKind.session, "The licence request could not be generated", error);
    }
    return session.sessionId;
  }

  async #OnMessage(session, event) {
    let response;
    try {
      response = await this.#requestLicence({
        keySystem: this.#access.keySystem,
        sessionId: session.sessionId,
        messageType: event.messageType,
        message: event.message,
      });
    } catch (error) {
      throw new EmeError(EmeErrorKind.licenceRequest, "The licence request failed", error);
    }
    try {
      await session.update(response);
    } catch (error) {
      throw new EmeError(EmeErrorKind.session, "The licence response was rejected", error);
    }
  }

  #OnKeyStatuses(session) {
    const statuses = [];
    session.keyStatuses.forEach((status, keyId) => {
      statuses.push({ keyId: hex(keyId), status: statusNames[status] ?? status });
    });
    this.#onKeyStatuses({ sessionId: session.sessionId, statuses });
    if (statuses.some(({ status }) => status === "expired")) {
      this.#onError(new EmeError(EmeErrorKind.keyExpired, "A content key expired"));
    } else if (statuses.some(({ status }) => status === "internal_error")) {
      this.#onError(new EmeError(EmeErrorKind.keyInternal, "The content decryption module reported an internal error"));
    }
  }

  #policyBlocks() {
    const policy = this.#api.document?.permissionsPolicy ?? this.#api.document?.featurePolicy;
    return typeof policy?.allowsFeature === "function" && policy.allowsFeature("encrypted-media") === false;
  }

  async Close() {
    if (this.#closed) {
      return;
    }
    this.#closed = true;
    if (this.#listener) {
      this.#element.removeEventListener("encrypted", this.#listener);
    }
    const sessions = [...this.#sessions.values()];
    this.#sessions.clear();
    await Promise.allSettled(sessions.map((session) => session.close()));
    if (this.#mediaKeys) {
      await Promise.resolve(this.#element.setMediaKeys(null)).catch(() => {});
    }
  }
}
