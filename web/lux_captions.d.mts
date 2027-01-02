import type { LuxPlayer } from "./lux.d.ts";

export interface LuxCaptionFrame {
  readonly changed: boolean;
  readonly version: number;
  readonly showing: number;
  readonly cueCount: number;
}

export type LuxCaptionAnchor = "start" | "centre" | "end";

export interface LuxCaptionAxis {
  readonly from: "start" | "end";
  readonly anchor: LuxCaptionAnchor;
  readonly unit: "percent" | "lines";
  readonly offset: number;
  readonly extent: number | null;
}

export interface LuxCaptionEmphasis {
  readonly style: "auto" | "filled" | "open";
  readonly symbol: "circle" | "dot" | "sesame";
  readonly position: "outside" | "before" | "after";
  readonly colour: string | null;
}

export interface LuxCaptionRun {
  readonly text: string;
  readonly voice: string;
  readonly language: string;
  readonly classes: readonly string[];
  readonly bold: boolean;
  readonly italic: boolean;
  readonly underline: boolean;
  readonly font_family: string | null;
  readonly font_size: number;
  readonly colour: string | null;
  readonly background: string | null;
  readonly emphasis?: LuxCaptionEmphasis;
}

export interface LuxCaptionCue {
  readonly track: number;
  readonly id: string;
  readonly start_us: number;
  readonly end_us: number;
  readonly region: string | null;
  readonly writing_mode: "horizontal" | "vertical_rl" | "vertical_lr";
  readonly direction: "ltr" | "rtl";
  readonly text_align: "left" | "centre" | "right";
  readonly placement: "flow" | "fixed";
  readonly box: { readonly horizontal: LuxCaptionAxis; readonly vertical: LuxCaptionAxis };
  readonly fade_in_us: number;
  readonly fade_out_us: number;
  readonly font_size_basis_height: number;
  readonly line_height: number;
  readonly runs: readonly LuxCaptionRun[];
  readonly ruby: string | null;
  readonly shear?: number;
}

export interface LuxCaptionPreferences {
  readonly enabled: boolean | null;
  readonly font_family:
    | "default" | "monospace_serif" | "proportional_serif" | "monospace_sans"
    | "proportional_sans" | "casual" | "cursive" | "small_caps" | null;
  readonly font_size_scale: number | null;
  readonly text_color: string | null;
  readonly text_opacity: number | null;
  readonly background_color: string | null;
  readonly background_opacity: number | null;
  readonly window_color: string | null;
  readonly window_opacity: number | null;
  readonly edge_style: "none" | "raised" | "depressed" | "uniform" | "drop_shadow" | null;
  readonly position_offset_percent: number | null;
}

export interface LuxCaptionRegionBackground {
  readonly track: number;
  readonly region: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly colour: string;
}

export interface LuxCaptionRegionFlow {
  readonly track: number;
  readonly region: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly scroll: boolean;
}

export interface LuxCaptionBitmapCue {
  readonly id: string;
  readonly track: number;
  readonly root_aspect_ratio?: number;
  readonly region: { readonly x: number; readonly y: number; readonly width: number; readonly height: number } | null;
  readonly start_us: number;
  readonly end_us: number;
  readonly width: number;
  readonly height: number;
}

export interface LuxCaptionStyle {
  readonly id: string | null;
  readonly text: string;
  readonly edge_style: "none" | "raised" | "depressed" | "uniform" | "drop_shadow" | null;
  readonly outline: { readonly colour: string; readonly width: number } | null;
  readonly shadow: { readonly colour: string; readonly x: number; readonly y: number } | null;
  readonly background: { readonly colour: string; readonly padding: number; readonly radius: number };
  readonly window: string;
  readonly font_family:
    | "default" | "monospace_serif" | "proportional_serif" | "monospace_sans"
    | "proportional_sans" | "casual" | "cursive" | "small_caps";
  readonly font_size_scale: number;
}

export interface LuxCaptionDocument {
  readonly version: number;
  readonly showing: number;
  readonly safe_area: { readonly inset_percent: number };
  readonly avoid_controls: boolean;
  readonly preferences: LuxCaptionPreferences;
  readonly style: LuxCaptionStyle;
  readonly cues: readonly LuxCaptionCue[];
  readonly region_backgrounds: readonly LuxCaptionRegionBackground[];
  readonly region_flows: readonly LuxCaptionRegionFlow[];
  readonly bitmap_cues: readonly LuxCaptionBitmapCue[];
}

export interface LuxCaptionSource {
  take(): LuxCaptionFrame;
  read(): LuxCaptionDocument;
  readBitmap?(bitmap: LuxCaptionBitmapCue): Uint8ClampedArray | null;
}

export declare class LuxCaptions implements LuxCaptionSource {
  private constructor();
  static create(player: LuxPlayer): LuxCaptions;
  readonly released: boolean;
  take(): LuxCaptionFrame;
  read(): LuxCaptionDocument;
  readBitmap(bitmap: LuxCaptionBitmapCue): Uint8ClampedArray | null;
  release(): void;
}
