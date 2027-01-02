# How the player behaves

What viewers see in the web player before you change anything, and why it works that way.

## Controls come and go

The controls appear when the pointer moves, when the viewer taps the picture or when they press a key. They leave after
a few seconds without activity. The theme decides how long: Dawn waits 2.5 seconds for a mouse, 3 for a finger and 4 for
a television remote, because each of them needs a different amount of time.

They stay while the viewer uses them. To keep them on screen all the time, use the `controls=always`
[theme option](change-the-theme.md#options).

## Subtitles move out of the way

When the controls appear, the subtitles move up. When the controls leave, the subtitles go back down. Nothing covers the
words, and nothing leaves them floating in the middle of the picture.

## Seeking lands where you let go

While the viewer drags the seek bar, the picture follows the exact frame under the pointer, and the film continues from
that frame. Many players jump back to the nearest stored frame instead.

Showing exact frames takes more work, so a slow device can use quicker, rougher pictures during the drag:
`playback.seek.drag_mode` set to `fast`. The frame where the viewer lets go is still exact.

## Quality changes by itself

Lux measures the connection and picks the best quality it can keep up with. It goes up only when enough of the film is
already loaded, 8 seconds by default, so that a better picture does not cause a stop. Viewers can choose a quality in the
settings menu, and it stays until they choose Auto again.

## When the connection fails

The loading sign waits half a second, so a short gap does not flash on the screen. If a request fails, Lux tries again
up to three times and waits longer each time. It then uses another source or quality if the stream has one. Only when
nothing works does the viewer see an error, with a button to try again when that can help.

## Keyboard, finger and remote

| Input | What it does |
|---|---|
| `Space` or `k` | Play or pause |
| `j` and `l` | Back or forward 10 seconds, two steps of 5 |
| `m`, `c`, `f` | Mute, subtitles, full screen |
| Tap | Show or hide the controls |
| Double tap on a side | Back or forward one step |
| Remote arrows and Enter | Move between the controls and press one |

If your page has its own shortcuts, turn off the single-key ones with `ui.keyboard_shortcuts.enabled`. The player still
works from the keyboard: see [accessibility](accessibility.md).

## Full screen and picture in picture

Full screen shows the whole player, with its theme. On phones whose browser does not allow that, the browser's own
player can take over, with its own controls. Set `ui.fullscreen.mode` to `pseudo` to fill the page with Lux instead.

Picture in picture appears only where the browser offers it. The small window belongs to the browser, so it does not
show the theme.

## Ads

During an ad, the controls become a small bar with the time left. The film waits, and it continues from the same place.
Seeking, subtitles and speed are hidden, because they do not apply to the ad. See [ads](ads.md).

## Who decides what

Three people have a say, and Lux keeps them apart:

| Who | Decides | For example |
|---|---|---|
| Your page | How the player works | Seek step, keyboard shortcuts, full screen |
| The theme | How it looks and feels | Colours, bar height, when the controls hide |
| The viewer | What suits them now | Volume, quality, subtitles |

What the viewer chooses wins over what your page set. What belongs to the theme cannot be changed from the page, so a
theme always looks the way it was designed. The [settings reference](../reference/settings/README.md) lists every
setting.
