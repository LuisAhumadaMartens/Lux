export const homeFilm = "https://media.lux.cat/samples/golden-gate/master.m3u8";

export const homeSubtitles = Object.freeze([
  Object.freeze({ language: "en", label: "English", file: "golden-gate.en.vtt" }),
  Object.freeze({ language: "es", label: "Español", file: "golden-gate.es.vtt" }),
  Object.freeze({ language: "ca", label: "Català", file: "golden-gate.ca.vtt" }),
]);

export const captionMode = Object.freeze({ disabled: 0, hidden: 1, showing: 2 });

export function followLanguage(tracks, tag) {
  const language = tag.split("-")[0].toLowerCase();
  const shown = tracks.filter((track) => track.mode === captionMode.showing);
  const wanted = tracks.find((track) => track.language.split("-")[0].toLowerCase() === language);
  if (shown.length === 0 || wanted === undefined || shown.includes(wanted)) {
    return false;
  }
  for (const track of shown) {
    track.mode = captionMode.disabled;
  }
  wanted.mode = captionMode.showing;
  return true;
}

export function matchScreen(player, screen) {
  player.setSetting("video.preferred_range", screen.matches ? "auto" : "sdr");
}
