# Control the player from your code

`embed` in [the web guide](web.md) returns the player. If you know the browser's own `<video>` element, you know most of
it already.

```js
await player.play();
player.pause();

player.currentTime = 30;
player.volume = 0.5;
player.muted = true;
player.playbackRate = 1.25;
```

Times are in seconds. Volume goes from `0` to `1`. Browsers often refuse to start with sound before the viewer has
touched the page, and then `play()` fails. Catch that, and show your own button or start muted:

```js
player.play().catch(() => {
  player.muted = true;
  return player.play();
});
```

## Know what is happening

```js
player.addEventListener("playing", () => console.log("playing"));
player.addEventListener("timeupdate", () => console.log(player.currentTime, player.duration));
player.addEventListener("ended", () => console.log("finished"));
player.addEventListener("error", () => console.error(player.error.code, player.error.message));
```

## Choose the quality

Each quality of the stream is a video track. Select one to keep it, or go back to automatic:

```js
const wanted = player.getVideoTracks().find((track) => track.playable && track.height === 720);
if (wanted) {
  player.selectVideoTrack(wanted.id);
}

player.clearVideoTrackSelection();
```

## Change a setting

```js
player.setAppSetting("ui.controls.seek_step_ms", 10000);
```

`setAppSetting` is for your page. What the viewer chooses in the player still wins over it. The
[settings reference](../reference/settings/README.md) lists every setting and says when a change takes effect: some apply
at once, others with the next film.

## Change the film, or finish

```js
document.querySelector("lux-player").src = "https://media.lux.cat/samples/chile/master.m3u8";
```

When you no longer need the player, take it off the element and release its memory:

```js
document.querySelector("lux-player").detachPlayer();
player.dispose();
```
