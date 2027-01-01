import json

WEB_PATH = "web/generated/volume_defaults.mjs"
CSS = {
    "side-height": "24px",
    "side-before": "13px",
    "side-after": "5px",
    "up-width": "44px",
    "up-height": "124px",
    "up-open-clip": "inset(0 -8px)",
    "capsule-width": "38px",
    "capsule-radius": "19px",
    "capsule-touch-width": "48px",
    "capsule-touch-radius": "24px",
    "capsule-border": "1px solid rgb(255 255 255 / 16%)",
    "glass-fallback": "rgb(16 18 30 / 68%)",
    "capsule-closed-clip": "inset(calc(100% - 38px) 0 0 0 round 19px)",
    "capsule-touch-closed-clip": "inset(calc(100% - 48px) 0 0 0 round 24px)",
    "capsule-open-clip": "inset(0 -1px round 19px)",
    "capsule-touch-open-clip": "inset(0 -1px round 24px)",
    "input-side-inset": "-8px auto auto -10px",
    "input-side-width": "calc(100% + 20px)",
    "input-side-height": "calc(100% + 16px)",
    "input-edge-clip": "inset(0 0 17px)",
    "input-up-inset": "4px 0 auto",
    "input-up-height": "calc(100% - 8px)",
    "input-capsule-inset": "3px -2px auto",
    "input-capsule-width": "calc(100% + 4px)",
    "input-capsule-height": "calc(100% - 6px)",
    "track-empty": "rgb(255 255 255 / 30%)",
    "fill-shadow": "0 1px 4px rgb(0 0 0 / 25%)",
    "knob-size": "14px",
    "knob-offset": "-7px",
    "knob-shadow": "0 2px 6px rgb(0 0 0 / 50%)",
    "focus-outline": "2px solid rgb(255 255 255)",
    "focus-outline-offset": "5px",
    "up-track-inset": "14px auto 14px 50%",
    "bare-shadow": "0 1px 2px rgb(0 0 0 / 30%), 0 1px 7px rgb(0 0 0 / 40%)",
    "capsule-track-inset-block": "13px",
}


def render_css():
    return "".join(f"  --lux-volume-{name}: {value};\n" for name, value in CSS.items())


def render_web():
    return f"export const VOLUME_DEFAULTS = {json.dumps(CSS, indent=2)};\n"
