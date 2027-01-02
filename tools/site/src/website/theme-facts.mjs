const layouts = { two_rows: "Two rows", inline: "One row", edge: "Along the lower edge", split: "Times above the bar" };
const menus = { panel: "Compact panel", list: "Quiet list", sheet: "Glass sheet", drawer: "Side drawer" };
const centres = { none: "None", bare: "Icon only", disc: "On a disc", glass: "On glass" };
const volumes = { sideways: "Opens sideways", upwards: "Opens upwards" };
const knobs = { awake: "When the pointer is near", always: "Always", never: "Never" };
const skips = { arrow: "Arrow", number: "Number", icon: "Icon" };
const separators = { slash: " / ", bar: " | ", dot: " · " };

function clock({ clock, settings }) {
  if (clock?.mode === "split_remaining") return "0:13 … −0:41";
  if (clock?.mode === "split_total") return "0:13 … 0:54";
  const separator = separators[settings["ui.time.separator"]];
  return separator && "0:13" + separator + "0:54";
}

export function themeFacts(theme, t) {
  const value = (key) => theme.settings[key];
  const words = (names, key) => Object.hasOwn(names, key) ? t(names[key]) : undefined;
  const rest = value("ui.progress.rest_height_px");
  const awake = value("ui.progress.awake_height_px");
  const hide = value("ui.controls.auto_hide_ms");
  return [
    [t("Layout"), words(layouts, theme.layout)],
    [t("Settings menu"), words(menus, theme.settingsMenu)],
    [t("Play button in the middle"), words(centres, value("ui.controls.centre_play"))],
    [t("Volume"), words(volumes, value("ui.controls.volume_direction"))],
    [t("Bar"), rest && awake && (rest === awake ? `${rest} px` : `${rest} px → ${awake} px`)],
    [t("Handle on the bar"), words(knobs, value("ui.progress.knob"))],
    [t("Skipping shows"), words(skips, value("ui.controls.skip_feedback"))],
    [t("Time"), clock(theme)],
    [t("Controls hide after"), hide && `${hide / 1000} s`],
  ].filter(([, fact]) => fact);
}
