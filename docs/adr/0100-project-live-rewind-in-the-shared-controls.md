# 0100 — Project live rewind in the shared controls

- **Status:** Accepted
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2879

## Decision

Keep the live position, edge allowance and recovery from [ADR-0060][live].
Carry the rewind window type on the source timeline. An HLS event grows when its active
media playlists declare `EXT-X-PLAYLIST-TYPE:EVENT`. A DASH window grows while it retains
the start of the first Period and declares no time-shift depth. Other live windows slide.

Project the seek bar only when DVR is enabled for the current load and at least 30 seconds
of media are available to rewind. A disabled DVR can still expose a seekable live region
that spans the hold-back and edge allowance.
The threshold applies to the controls and leaves the player API's seekable range and DVR
setting intact. The LIVE action remains available as the window grows. A growing bar
fills to the edge when live, and follows the playhead as a fraction of the current window
when behind. A sliding bar also fills to the edge while live.

The optional `seek_bar.live_offset_us` field gives the clock beside LIVE. At the edge
it is elapsed event time for a growing window. Behind the edge it gives the signed
difference from the window end. Omit the field for a short or disabled DVR window and
at the edge of a sliding window. Renderers may update the behind clock between snapshots
using the playhead. Suppress speed, chapter marks and ad marks in live controls.

Use a filled LIVE badge with a red dot at the edge and an outlined badge behind it.
These are the defaults until themes can supply the LIVE badge appearance. Activation
uses the shared seek-to-live action, including activation through platform accessibility.

[live]: 0060-publish-one-live-timeline-from-the-source-and-decide-live-state-in-the-state-machine.md
