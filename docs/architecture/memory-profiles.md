# Memory profiles

`perf.profile` selects `auto`, `standard` or `low_memory`. `auto` selects the
low-memory profile when the port reports a low-RAM flag, total physical memory
at or below 1 GiB, or a browser memory estimate at or below 1 GiB. When no
signal is reported, it selects `standard`. Ports report these values through
`Port::GetDeviceMemorySignals`, which the player reads once when it is created;
Umbra does not include Android, Apple or browser headers. The web port reports
`navigator.deviceMemory` where the browser exposes it.

The low-memory profile starts with a 10-second forward goal, a 2-second back
goal, a 32 MiB video sample budget and a 4 MiB audio sample budget. These
starting values are provisional until the device budget work in #263 measures
them. Configured buffer values can lower these limits. The profile caps video
height at `perf.low_memory.max_video_height`, whose provisional default is
1080 pixels. Moderate and critical memory pressure lower the maximum height to
720 and 480 pixels respectively; a normal-pressure signal restores the
profile's limit. The state machine independently trims the sample store's back
buffer, and the buffer policy reduces its active byte budgets and forward goal.

ABR applies the cap before it selects a rendition. In the low-memory profile
the cap is always in force; in the standard profile only moderate and critical
pressure set one. When an output or setting cap is also in force, the lower one
wins, and the player reports the memory cap as a setting cap. The policy is
integrated with the existing buffer manager and Penumbra pressure observer.

The current port sample contract cannot evict samples already owned by a
decoder or renderer, and this branch has no thumbnail, surface or texture cache
trim interface. Pressure handling therefore trims the engine's sample store
behind the playhead and reduces future quality and buffering without stopping playback; it cannot
claim that platform allocations have been released. Android signals and
lifecycle callbacks, Apple signals and warning notifications, desktop memory
signals, browser quota retry, a frame-rate cap, ad-pipeline changes and the
1 GB device soak remain platform or follow-up work. `perf.profile` and
`perf.low_memory.max_video_height` are not yet read from the player's settings,
so the profile follows the port's signals with the default height.
