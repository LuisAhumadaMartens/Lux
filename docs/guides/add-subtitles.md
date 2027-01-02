# Add subtitles

If your stream already has subtitles, they appear in the player's menu and you have nothing to do. To add a file of your
own, give the player its address:

```js
const subtitles = 0;
const showing = 2;

const address = new URL("/films/shore.en.vtt", location.href).href;
const track = player.addTextTrackFromUrl(address, subtitles, "English", "en");
track.mode = showing;
```

The example uses `new URL` to give the player the full address of the file.

The last two values are the name that viewers see and the language code. Lux reads WebVTT, SubRip (`.srt`), TTML and the
common parts of ASS. It recognises the format from the content of the file.

If the file is on another server, that server must allow cross-origin requests.

## More than one language

Add each file, and show only the one you want. Viewers find them all in the menu.

```js
const languages = [["en", "English"], ["es", "Español"], ["ca", "Català"]];

for (const [code, name] of languages) {
  const address = new URL(`/films/shore.${code}.vtt`, location.href).href;
  const track = player.addTextTrackFromUrl(address, 0, name, code);
  track.mode = code === "es" ? 2 : 0;
}
```

A mode of `0` is off and `2` is showing. To change the language later, switch the modes:

```js
for (const track of player.getTextTracks()) {
  track.mode = track.language === "ca" ? 2 : 0;
}
```

## Good to know

- Tracks belong to the film that is open. Add them again after you change the film.
- Viewers can change the size, the colours and the background. [Text and captions](text-and-captions.md) explains that,
  and every format in detail.
