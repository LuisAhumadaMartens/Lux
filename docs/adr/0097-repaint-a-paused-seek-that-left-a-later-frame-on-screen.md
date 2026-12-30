# 0097 — Repaint a paused seek that left a later frame on screen

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2864

## Context

WebKit on macOS can leave a later frame on screen after a paused backward seek to media that is not buffered. The
element reports the requested position, `seeked` has fired and the buffer holds the destination, but the picture is the
first frame of the next group of pictures. It stays until a seek to another frame.

Replaying the `SourceBuffer` calls of one failing seek in a page without Lux reproduces it in Playwright WebKit 27.2:

- the key frame at 6.0 s, then fragments up to 7.24 s, 8.44 s and 8.56 s, for a seek to 7.3 s;
- the picture at the end is the frame at 8.0 s, and `requestVideoFrameCallback` reports that media time each time the
  picture is wrong;
- appending the same bytes in one call shows the right frame.

The append boundaries follow the network, so the driver cannot choose them. The following were tried against the same
replay:

| Change | Result |
|---|---|
| Hold the fragments from 8.0 s until `seeked` | The element often never fires `seeked` |
| Assign the same position again after the fault | The picture does not change |
| Seek only after the destination is buffered | Right picture, but the removals then precede the seek |
| Assign the position again while the element is still seeking | Mostly right, with a second seek on every engine |
| Step to another frame and back after the fault | Right picture in every run |

Why WebKit draws the later frame is not established.

## Decision drivers

- A paused viewer sees the frame at the position the player reports.
- The order of [ADR-0058](0058-seek-the-element-before-clearing-buffers-that-do-not-hold-the-destination.md) and
  [ADR-0081](0081-empty-the-buffers-of-a-seek-ahead-only-after-the-element-announces-the-seek.md) stays, because Linux
  WebKit keeps a wrong clock when removals come before a seek.
- No user-agent detection. An element that draws the right frame sees no change.

## Considered options

1. **Repaint on evidence** — watch the presented frames after a seek and step away and back when the picture is wrong.
2. **Seek after the destination is buffered** — assign `currentTime` once the appends have reached the position.
3. **Restart every seek** — assign the position again as soon as the destination is buffered.

## Decision

Chosen option: **1**.

After a reset with a position, the MSE driver follows the element's presented frames with
`requestVideoFrameCallback`. The picture is wrong when the element is paused and not seeking, and the last presented
frame is more than 50 ms later than the current time, on two snapshot ticks in a row.

The driver then assigns a position 100 ms earlier, or 100 ms later when the earlier one is not buffered, waits for that
seek and assigns the position again. It does this at most once for each reset. With neither neighbour buffered it
leaves the picture alone.

While it repaints, the driver sends no element snapshot, so the player's position, state and events do not change.
If a positioned reset takes over during a repaint, snapshot suppression continues until the replacement reset
commits its epoch. Playback, another position from the player, a reset and `close` end the watch. Once the original
seek settles, a native `seeking` event during a seek or a change in the observed clock ends its frame watch, including
for nearby positions. The reset seek must also settle at the clock value read back immediately after its assignment.
When playback starts during a repaint,
the driver restores the position if the element still reports the exact time it reported just after the temporary
assignment. A change to that time cancels the repaint, including a page seek to a nearby position. The element's
seek events carry no identifier for a page seek that reports the same time. If the temporary seek still owns the
position after ten snapshot ticks, the driver returns without waiting for it to finish.

This relaxes one driver of ADR-0058: a reset that meets the fault makes three native seeks, not one.

## Consequences

**Positive**

- A paused seek in Safari and WebKit ends on the right picture.
- Engines that draw the right frame make no extra seek.
- A test with a fake element covers the decision without depending on timing.

**Negative / costs**

- When the fault occurs, a page listening on the media element sees two more `seeking` and `seeked` pairs, and the
  evidence recorder of [ADR-0052](0052-record-what-a-player-presents-in-one-log-and-check-it-with-one-tool.md) opens a
  ticket for each.
- The wrong picture is visible for a few hundred milliseconds before it is replaced.
- A browser without `requestVideoFrameCallback`, or one that does not report the wrong frame through it, keeps the
  picture it drew.

**Follow-ups**

- Report the fault to WebKit with the replayed calls, and remove the repaint when the supported versions no longer need
  it.

## Pros and cons of the options

### Option 1 — Repaint on evidence

- Good, because it changes nothing for an element that behaves.
- Bad, because it corrects the fault after it shows.

### Option 2 — Seek after the destination is buffered

- Good, because it is one seek and the wrong picture never appears.
- Bad, because every reset takes a new order, the element reports the old position while the media loads, and it undoes
  the order that ADR-0058 and ADR-0081 chose for Linux WebKit.

### Option 3 — Restart every seek

- Good, because it needs no frame callback.
- Bad, because every seek becomes two on every engine, and it misses the seek that completes before the driver acts.

## References

- [Web MSE output path](../architecture/web-mse-player.md),
  [ADR-0058](0058-seek-the-element-before-clearing-buffers-that-do-not-hold-the-destination.md),
  [ADR-0081](0081-empty-the-buffers-of-a-seek-ahead-only-after-the-element-announces-the-seek.md)
- [HTML: `requestVideoFrameCallback`](https://wicg.github.io/video-rvfc/)
