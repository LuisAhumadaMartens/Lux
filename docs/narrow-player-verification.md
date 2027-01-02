# Narrow player verification

The compact landscape layout applies from 240 through 339 px. The statistics text and scrolling rules apply below 480 px in landscape. The official themes select the compact features through theme settings. Themes written for the older contracts retain their existing defaults.

All compact-player items in this report are implemented on web and desktop.

## Layout and behaviour

The web moment tests use Chromium with the release WebAssembly bindings. The desktop moment test uses the production layout and painter. Both cover all 17 official themes at 240, 300, 339 and 340 px and in an upright player. Mouse and touch are exercised in English, Catalan and mirrored right-to-left text.

| Item | Web | Desktop |
| --- | --- | --- |
| Statistics below 480 px | Done. The moment tests check 12 px text and vertical scrolling. The scrolling test sends wheel and finger gestures. | Done. The moment test checks 12 px text and the scrolled layout. The statistics tests exercise scrolling and action placement. |
| Statistics geometry and first three rows | Done. The moment tests measure the 86 px name column, 10 px vertical padding, 12 px side padding and the 28 px clearance on the first three rows. | Done. The layout uses the same columns and padding, with clearance applied per row. The moment test checks that Close and Copy fit and the panel scrolls. |
| End without Up next | Done. The moment tests check centred Replay, visible Settings and Full screen, a hidden seek line, blocked seek input and cleared glass. The Replay test checks the 200 ms fade, restored line and reduced motion. | Done. The moment test checks centred Replay, visible Settings and Full screen, and removal of the seek hit target. The painter uses the same 200 ms fade and clears the glass behind the controls. |
| End with Up next and TV Replay | Done. The moment tests check a card 44 px above the bottom, the hidden line and the remaining bar Replay. The Replay test also checks the TV exception. | Done. The moment test checks the same card position, seek removal and bar Replay, including the TV exception. |
| List settings | Done. The moment tests check the leading category column’s 90 px limit and the full quality label beside it. The choice dot keeps its fixed size. | Done. The moment test checks the category limit. The layout places choices in the remaining width and preserves the existing choice-dot size. |
| Sheet and drawer settings | Done. The moment tests check that the title lines up with Close and the quality label uses 11 px text on one line. | Done. The moment test checks that the heading and Close line up. The layout shapes the quality label at 11 px and fits it on one line. |
| Loading, reconnecting and notice captions | Done. The moment tests check caption suppression and notices without an icon or Close. The input tests check that English notices use at most two lines. The existing notice expiry dismisses the text. | Done. The moment test checks the spinner and text-only notice layout, the English line limit and that the painter suppresses captions for all three states. The existing notice expiry still applies. |
| Reconnecting placement | Done. The moment tests measure 20 px below the ring centre, 24 px with a disc, and the control-row placement in Daylight and Opal. | Done. The moment test checks the ring-relative offsets and that the label fits. Both presenters passed the refreshed Beam connection screenshots. Daylight and Opal use the control row. |
| Error details | Done. The moment tests scroll the body, check stationary Back and the bottom fade, and verify that returning to the summary resets the scroll position. | Done. The moment test scrolls the body and checks that the heading stays fixed. The painter clips the scrollable region below the header and draws the bottom fade. |
| Beam error titles | Done. Beam’s moment test checks titles inside the player. The input test checks the centre of each line and measures two lines in Catalan at 240 px. | Done. The moment test measures the centre of each title line and checks that the Catalan title wraps to two lines at 240 px. |
| Built-in ads | Done. The moment tests cover muted and unmuted controls on one row, text-only Skip, and clearance above the ad. They check 8 px glass side padding, 7 px glass gaps and 8 px touch gaps. Provider-owned controls keep their own layout. | Done. The moment test checks the single row, text-only Skip in both sound states, its stable position and the clearance above the ad. The bar uses the same narrow glass and touch measurements. |
| Laser and Beam touch seeking | Done. The moment tests send finger contact to the seek line and check that captions hide during contact. | Done. The moment test checks the caption painter with and without a touch on the seek line. |

## Input and the 340 px boundary

The input matrices cover all 17 themes at 240, 300, 339 and 340 px with mouse, touch, keyboard and TV input. They check that Pause is available, that touch offers one Play or Pause control, and that keyboard and remote focus is visible on the bar buttons. They also check the visible control faces for clipping and overlap. Chromium exercises the Play and Pause activation events. Desktop checks the layout, hit testing and painted focus with the native input model.

At 340 px, the web comparison recorded 170 samples on each side of the compact changes. These covered playback controls for all four inputs and ended, Up next and notice states in desktop and TV layouts. All measurements matched in the run with the official page stylesheet. They also matched in the separate run using component styling alone. The desktop test compares the Replay and seek hit rectangles at 340 px with compact Replay enabled and disabled. The landscape statistics rules below 480 px still apply at 340 px.

## Results

| Check | Result |
| --- | --- |
| Debug and release WebAssembly builds | Both passed |
| Desktop CTest | 7 passed, including 510 moment configurations, 272 input configurations, both renderer checks for the Beam connection screenshots and the literal checks |
| WebAssembly CTest | 6 passed |
| Chromium moment and input tests | 19 moment, Replay and scrolling tests and 17 input tests passed in batches, covering 510 moment configurations and 272 input configurations |
| Chromium ad regression checks | 11 passed, including narrow resizing, TV, muted-ad animation, longer labels and provider-control input at 240, 300, 339 and 340 px |
| Chromium 340 px comparison | 170 of 170 samples matched with the page stylesheet, and 170 of 170 matched using component styling alone |

The fixture using component styling alone still clips legacy notices at 340 px on both sides of the comparison. With the official page stylesheet, all 34 notice samples fit. The earlier wider desktop sweep still has eight screenshot differences involving focus, touch playback or action order. Those reference images were preserved. The checks here use Chromium and native desktop harnesses. Physical touchscreens, TV remotes and a live ad provider were outside this verification.
