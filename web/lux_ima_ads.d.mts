export declare const IMA_SDK_URL: string;
export declare const IMA_DEBUG_SDK_URL: string;

export type LuxImaErrorStage = "load" | "create" | "request" | "playback";

export declare class LuxImaError extends Error {
  constructor(stage: LuxImaErrorStage, message: string, providerCode?: string);
  readonly stage: LuxImaErrorStage;
  readonly providerCode: string;
}

export interface LuxImaSdkLoadOptions {
  document?: Document;
  scope?: typeof globalThis;
  url?: string;
  debug?: boolean;
  timeoutMs?: number;
}

export declare function loadImaSdk(options?: LuxImaSdkLoadOptions): Promise<unknown>;

export interface LuxImaAdsCapabilities {
  readonly rendersOwnUi: true;
  readonly ownsSkipControl: true;
  readonly firesOwnBeacons: true;
  readonly supportsPreloading: false;
  readonly needsContentVideoElement: true;
}

export declare const IMA_ADS_CAPABILITIES: LuxImaAdsCapabilities;

export interface LuxImaContentPlayback {
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxImaAdsOptions {
  api: unknown;
  videoElement?: HTMLVideoElement | null;
  adContainer: HTMLElement;
  contentPlayback?: LuxImaContentPlayback;
  locale?: string;
  ppid?: string;
  playerVersion?: string;
  renderingSettings?: Readonly<Record<string, unknown>>;
  vpaidMode?: LuxImaVpaidMode;
  maxRedirects?: number;
  customPlayback?: boolean;
}

export interface LuxImaAdRequest {
  adTagUrl?: string;
  adsResponse?: string;
  width?: number;
  height?: number;
  nonLinearHeight?: number;
  adWillAutoPlay?: boolean;
  adWillPlayMuted?: boolean;
  continuousPlayback?: boolean;
  vastLoadTimeoutMs?: number;
  omidAccessMode?: LuxImaOmidAccessMode;
}

export type LuxImaOmidAccessMode = "limited" | "creative" | "full";

export type LuxImaVpaidMode = "disabled" | "enabled" | "insecure";

export interface LuxImaAdsLoaded {
  cuePoints: number[];
}

export interface LuxImaAdsStartOptions {
  width?: number;
  height?: number;
  viewMode?: unknown;
}

export interface LuxImaBreakDetail<T extends string> {
  type: T;
  breakId: string;
}

export interface LuxImaAdDetail<T extends string> extends LuxImaBreakDetail<T> {
  adId: string;
  creativeId: string;
  podPosition: number;
  podSize: number;
  skippable: boolean;
  duration: number;
  skipOffset: number;
}

export interface LuxImaAdsLoadedDetail {
  type: "adsloaded";
  cuePoints: number[];
}

export interface LuxImaAdErrorDetail {
  type: "aderror";
  providerCode: string;
  message: string;
}

export interface LuxImaAdsEventMap {
  adsloaded: CustomEvent<LuxImaAdsLoadedDetail>;
  adbreakstart: CustomEvent<LuxImaBreakDetail<"adbreakstart">>;
  adbreakend: CustomEvent<LuxImaBreakDetail<"adbreakend">>;
  adstart: CustomEvent<LuxImaAdDetail<"adstart">>;
  adprogress: CustomEvent<LuxImaAdDetail<"adprogress"> & { currentTime: number }>;
  adquartile: CustomEvent<LuxImaAdDetail<"adquartile"> & { quartile: 1 | 2 | 3 }>;
  adclick: CustomEvent<LuxImaAdDetail<"adclick"> & { clickThroughUrl: string }>;
  adskippablestatechange: CustomEvent<LuxImaAdDetail<"adskippablestatechange">>;
  adskip: CustomEvent<LuxImaAdDetail<"adskip">>;
  adcomplete: CustomEvent<LuxImaAdDetail<"adcomplete">>;
  alladscompleted: CustomEvent<LuxImaAdDetail<"alladscompleted">>;
  adpause: CustomEvent<LuxImaAdDetail<"adpause">>;
  adresume: CustomEvent<LuxImaAdDetail<"adresume">>;
  admute: CustomEvent<LuxImaAdDetail<"admute">>;
  adunmute: CustomEvent<LuxImaAdDetail<"adunmute">>;
  adbuffering: CustomEvent<LuxImaAdDetail<"adbuffering">>;
  aderror: CustomEvent<LuxImaAdErrorDetail>;
}

export declare class LuxImaAds {
  constructor(options: LuxImaAdsOptions);
  readonly capabilities: LuxImaAdsCapabilities;
  readonly adsManager: unknown;
  readonly adsLoader: unknown;
  readonly adBreakActive: boolean;
  readonly cuePoints: number[];
  readonly cueMarkers: number[];
  initialize(): void;
  requestAds(description: LuxImaAdRequest): Promise<LuxImaAdsLoaded>;
  start(options?: LuxImaAdsStartOptions): boolean;
  contentComplete(): void;
  pause(): void;
  resume(): void;
  skip(): void;
  focus(): boolean;
  setVolume(volume: number): void;
  resize(width: number, height: number, viewMode?: unknown): void;
  fit(options?: { fullscreen?: boolean }): boolean;
  destroy(): void;
  addEventListener<K extends keyof LuxImaAdsEventMap>(
    type: K,
    listener: (event: LuxImaAdsEventMap[K]) => void,
    options?: boolean | AddEventListenerOptions,
  ): void;
  removeEventListener<K extends keyof LuxImaAdsEventMap>(
    type: K,
    listener: (event: LuxImaAdsEventMap[K]) => void,
    options?: boolean | EventListenerOptions,
  ): void;
}

export interface LuxImaBridgeBreak {
  readonly id: string;
  readonly contentStart: number;
}

export interface LuxImaBridgePlayer {
  readonly currentTime: number;
  readonly paused: boolean;
  readonly ended: boolean;
  play(): Promise<void> | void;
  pause(): void;
  setClientSideAdBreaks(breaks: readonly LuxImaBridgeBreak[]): boolean;
  reportClientSideAdBreak(id: string, time: number): boolean;
  endClientSideAdBreak(): void;
  addEventListener(type: "ended" | "emptied", listener: () => void): void;
  removeEventListener(type: "ended" | "emptied", listener: () => void): void;
}

export interface LuxImaBridgeOptions {
  ads: LuxImaAds;
  player: LuxImaBridgePlayer;
  toleranceSeconds?: number;
  resumeAfterBreak?: boolean;
}

export interface LuxImaBridge {
  readonly activeBreakId: string;
  readonly breaks: LuxImaBridgeBreak[];
  destroy(): void;
}

export declare function imaClientSideBreaks(cuePoints: readonly number[]): LuxImaBridgeBreak[];
export declare function bridgeImaAds(options: LuxImaBridgeOptions): LuxImaBridge;

export type LuxImaSessionState = "waiting" | "loading" | "requesting" | "ready" | "playing" | "skipped" | "destroyed";

export declare const IMA_SKIP_CODES: {
  readonly webcodecs: "ima_unavailable_on_webcodecs";
  readonly firstTap: "ima_first_tap_unavailable";
  readonly sdk: "ima_sdk_unavailable";
};

export interface LuxImaSessionPlayer extends LuxImaBridgePlayer {
  readonly committedOutput: "mse" | "webcodecs" | null;
  readonly autoplay: boolean;
  readonly muted: boolean;
  readonly duration: number;
  getSetting?(key: string): unknown;
  addEventListener(type: string, listener: (event: any) => void, options?: boolean | AddEventListenerOptions): void;
  removeEventListener(type: string, listener: (event: any) => void, options?: boolean | EventListenerOptions): void;
}

export interface LuxImaSessionElement extends EventTarget {
  readonly player: EventTarget | null;
  readonly videoElement: HTMLVideoElement;
  readonly adContainer: HTMLElement;
  cueMarkers: readonly number[];
  handFocusToAd?(moveFocus: () => boolean, options?: { requested?: boolean }): boolean;
  returnFocusFromAd?(): boolean;
}

export interface LuxImaAttachOptions {
  element?: LuxImaSessionElement;
  player?: LuxImaSessionPlayer;
  videoElement?: HTMLVideoElement | null;
  adContainer?: HTMLElement;
  gestureTarget?: EventTarget | null;
  adTagUrl?: string;
  adsResponse?: string;
  vastLoadTimeoutMs?: number;
  playerVersion?: string;
  renderingSettings?: Readonly<Record<string, unknown>>;
  layoutProbe?: boolean | { steps?: number };
  ResizeObserver?: typeof ResizeObserver;
  document?: Document;
  scope?: typeof globalThis;
}

export interface LuxImaOmidAccessDetail {
  type: "omidaccess";
  requested: LuxImaOmidAccessMode;
  applied: LuxImaOmidAccessMode;
  reason: "" | "not_in_iframe";
}

export interface LuxAdLayoutObstruction {
  kind: "hit" | "overlap";
  part: string;
  x?: number;
  y?: number;
}

export interface LuxAdLayoutProbe {
  rect: { x: number; y: number; width: number; height: number };
  samples: number;
  clear: boolean;
  obstructions: LuxAdLayoutObstruction[];
}

export interface LuxAdLayoutViolationDetail extends LuxAdLayoutProbe {
  type: "adlayoutviolation";
  trigger: "adbreakstart" | "adstart" | "resize" | "presentation";
}

export declare function probeAdLayering(options: { container: HTMLElement; steps?: number }): LuxAdLayoutProbe;

export interface LuxImaSessionEventMap extends LuxImaAdsEventMap {
  statechange: CustomEvent<{ type: "statechange"; state: LuxImaSessionState }>;
  omidaccess: CustomEvent<LuxImaOmidAccessDetail>;
  adlayoutviolation: CustomEvent<LuxAdLayoutViolationDetail>;
}

export interface LuxImaSession {
  readonly state: LuxImaSessionState;
  readonly ads: LuxImaAds | null;
  readonly bridge: LuxImaBridge | null;
  focusAd(): boolean;
  destroy(): void;
  addEventListener<K extends keyof LuxImaSessionEventMap>(
    type: K,
    listener: (event: LuxImaSessionEventMap[K]) => void,
    options?: boolean | AddEventListenerOptions,
  ): void;
  removeEventListener<K extends keyof LuxImaSessionEventMap>(
    type: K,
    listener: (event: LuxImaSessionEventMap[K]) => void,
    options?: boolean | EventListenerOptions,
  ): void;
}

export declare function attachImaAds(options: LuxImaAttachOptions): LuxImaSession;
