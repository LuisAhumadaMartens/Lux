const groups = {
  abr: ["Automatic quality", "Calidad automática", "Qualitat automàtica"],
  ads: ["Ads", "Anuncios", "Anuncis"],
  audio: ["Audio", "Audio", "Àudio"],
  buffer: ["Buffering", "Carga previa", "Càrrega prèvia"],
  dash: ["DASH", "DASH", "DASH"],
  decode: ["Decoding", "Decodificación", "Descodificació"],
  demux: ["Reading media files", "Lectura de archivos", "Lectura de fitxers"],
  drm: ["Protected video", "Video protegido", "Vídeo protegit"],
  engine: ["Engine", "Motor", "Motor"],
  hls: ["HLS", "HLS", "HLS"],
  live: ["Live", "En vivo", "En directe"],
  network: ["Network", "Red", "Xarxa"],
  observability: ["Logs", "Registros", "Registres"],
  perf: ["Performance", "Rendimiento", "Rendiment"],
  playback: ["Playback", "Reproducción", "Reproducció"],
  player: ["Player events", "Eventos del reproductor", "Esdeveniments del reproductor"],
  qoe: ["Quality reports", "Informes de calidad", "Informes de qualitat"],
  source: ["Opening a video", "Apertura de un video", "Obertura d’un vídeo"],
  streaming: ["Switching servers", "Cambio de servidor", "Canvi de servidor"],
  text: ["Subtitles", "Subtítulos", "Subtítols"],
  tracks: ["Audio and subtitle choice", "Elección de audio y subtítulos", "Tria d’àudio i subtítols"],
  ui: ["Controls and look", "Controles y aspecto", "Controls i aspecte"],
  video: ["Picture", "Imagen", "Imatge"],
};

export function settingGroups(lang) {
  const at = Math.max(0, ["en", "es", "ca"].indexOf(lang));
  return Object.fromEntries(Object.entries(groups).map(([key, names]) => [key, names[at]]));
}
