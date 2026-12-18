import type { LuxPlayer, LuxTimedMetadata } from "./lux.d.ts";

export declare const IMA_DAI_SDK_URL: string;

export type LuxImaDaiErrorStage = "load" | "create" | "request" | "stream";

export declare class LuxImaDaiError extends Error {
  constructor(stage: LuxImaDaiErrorStage, message: string);
  readonly stage: LuxImaDaiErrorStage;
}

export interface LuxImaDaiSdkLoadOptions {
  document?: Document;
  scope?: typeof globalThis;
  url?: string;
  timeoutMs?: number;
}

export declare function loadImaDaiSdk(options?: LuxImaDaiSdkLoadOptions): Promise<unknown>;

interface LuxImaDaiCommonRequest {
  format?: "hls" | "dash";
  apiKey?: string;
  authToken?: string;
  adTagParameters?: Readonly<Record<string, string>>;
  streamActivityMonitorId?: string;
  omidAccessModeRules?: Readonly<Record<string, string>>;
}

export type LuxImaDaiStreamRequest =
  | (LuxImaDaiCommonRequest & { kind: "live"; assetKey: string })
  | (LuxImaDaiCommonRequest & { kind: "vod"; contentSourceId: string; videoId: string })
  | (LuxImaDaiCommonRequest & { kind: "pod-live"; networkCode: string; customAssetKey: string })
  | (LuxImaDaiCommonRequest & { kind: "pod-vod"; networkCode: string });

export declare function createStreamRequest(api: unknown, description: LuxImaDaiStreamRequest): unknown;

export interface LuxImaDaiCuePoint {
  start: number;
  end: number;
  played: boolean;
}

export interface LuxImaDaiSeekPlan {
  seekTo: number;
  breaks: LuxImaDaiCuePoint[];
  resumeAt?: number;
}

export interface LuxImaDaiStreamOptions {
  api: unknown;
  videoElement: HTMLVideoElement;
  adUiElement?: HTMLElement | null;
  locale?: string;
  playSkippedBreaks?: "last" | "all" | "none";
  seek?: (streamTime: number) => void;
}

export interface LuxImaDaiLoadedStream {
  url: string;
  streamId: string;
}

export interface LuxImaDaiStreamEventMap {
  cuepointschange: Event;
  adbreakstart: Event;
  adbreakend: Event;
  error: Event & { error: LuxImaDaiError };
}

export declare class LuxImaDaiStream extends EventTarget {
  constructor(options: LuxImaDaiStreamOptions);
  readonly streamManager: unknown;
  readonly cuePoints: LuxImaDaiCuePoint[];
  readonly cueMarkers: number[];
  readonly adBreakActive: boolean;
  requestStream(description: LuxImaDaiStreamRequest): Promise<LuxImaDaiLoadedStream>;
  processMetadata(type: string, data: Uint8Array | Readonly<Record<string, string>>, timestamp: number): void;
  processTimedMetadata(metadata: { scheme: string; data: Uint8Array; pts: number } | LuxTimedMetadata): void;
  attachTimedMetadata(player: Pick<LuxPlayer, "setTimedMetadataListener">): void;
  detachTimedMetadata(): void;
  contentTimeForStreamTime(streamTime: number): number;
  streamTimeForContentTime(contentTime: number): number;
  previousCuePointForStreamTime(streamTime: number): LuxImaDaiCuePoint | null;
  planSeek(fromStreamTime: number, toStreamTime: number): LuxImaDaiSeekPlan;
  seek(fromStreamTime: number, toStreamTime: number): LuxImaDaiSeekPlan;
  destroy(): void;
  addEventListener<K extends keyof LuxImaDaiStreamEventMap>(
    type: K,
    listener: (event: LuxImaDaiStreamEventMap[K]) => void,
    options?: boolean | AddEventListenerOptions,
  ): void;
  removeEventListener<K extends keyof LuxImaDaiStreamEventMap>(
    type: K,
    listener: (event: LuxImaDaiStreamEventMap[K]) => void,
    options?: boolean | EventListenerOptions,
  ): void;
}
