const layouts = { two_rows: "twoRows", inline: "oneRow", edge: "alongTheLowerEdge", split: "timesAboveTheBar" };
const menus = { panel: "compactPanel", list: "quietList", sheet: "glassSheet", drawer: "sideDrawer" };
const centres = { none: "none", bare: "iconOnly", disc: "onADisc", glass: "onGlass" };
const volumes = { sideways: "opensSideways", upwards: "opensUpwards" };
const knobs = { awake: "whenThePointerIsNear", always: "always", never: "never" };
const skips = { arrow: "arrow", number: "number", icon: "icon" };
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
    [t("layout"), words(layouts, theme.layout)],
    [t("settingsMenu"), words(menus, theme.settingsMenu)],
    [t("playButtonInTheMiddle"), words(centres, value("ui.controls.centre_play"))],
    [t("volume"), words(volumes, value("ui.controls.volume_direction"))],
    [t("bar"), rest && awake && (rest === awake ? `${rest} px` : `${rest} px → ${awake} px`)],
    [t("handleOnTheBar"), words(knobs, value("ui.progress.knob"))],
    [t("skippingShows"), words(skips, value("ui.controls.skip_feedback"))],
    [t("time"), clock(theme)],
    [t("controlsHideAfter"), hide && `${hide / 1000} s`],
  ].filter(([, fact]) => fact);
}
