import type { LuxCaptionSource } from "./lux_captions.d.mts";

export interface CaptionMirrorOptions {
  readonly source?: LuxCaptionSource;
  readonly label?: string;
  readonly language?: string;
  readonly intervalMs?: number;
  readonly createCue?: (start: number, end: number, text: string) => VTTCue;
  readonly setTimer?: (callback: () => void, delay: number) => unknown;
  readonly clearTimer?: (token: unknown) => void;
}

export declare class CaptionMirror {
  constructor(video: HTMLVideoElement, options?: CaptionMirrorOptions);
  readonly running: boolean;
  start(): void;
  stop(): void;
  refresh(): void;
  dispose(): void;
}
