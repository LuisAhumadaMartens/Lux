import { captionMode, followLanguage, homeSubtitles } from "./home-source.mjs";

export function withTracks(player, use) {
  const tracks = [...player.getTextTracks()];
  try {
    use(tracks);
  } finally {
    for (const track of tracks) track.dispose();
  }
}

const added = new WeakMap();
const invalidArgument = 1;

function removeFilmSubtitles(player) {
  for (const track of added.get(player) ?? []) {
    try {
      player.removeTextTrack?.(track);
    } catch (error) {
      if (error?.status !== invalidArgument) throw error;
    } finally {
      track.dispose();
    }
  }
  added.delete(player);
}

export function addFilmSubtitles(player, film, tag) {
  removeFilmSubtitles(player);
  if (film !== "golden-gate") return;
  const tracks = [];
  addSubtitles(player, tag, track => tracks.push(track));
  added.set(player, tracks);
}

export function addSubtitles(player, tag, receive = track => track.dispose()) {
  const language = tag?.split("-")[0];
  for (const subtitle of homeSubtitles) {
    const url = new URL("../films/" + subtitle.file, import.meta.url).href;
    const track = player.addTextTrackFromUrl(url, 0, subtitle.label, subtitle.language);
    if (language !== undefined) track.mode = subtitle.language === language ? captionMode.showing : captionMode.disabled;
    receive(track);
  }
}

export function speak(element, tag) {
  element.lang = tag;
  if (!element.player) return;
  element.labels = {};
  withTracks(element.player, tracks => followLanguage(tracks, tag));
}
