\file lux/desktop_ui/desktop_window.h
Desktop window and UI host for a player on desktop builds.

\namespace lux::desktop_ui
Desktop window and control hosts for desktop builds.

\namespace lux::desktop_ui::internal
Internal desktop window integration helpers.

\struct lux::desktop_ui::DesktopWindowOptions
Typed options for the host-owned desktop window.

\var lux::desktop_ui::DesktopWindowOptions::title
Window title.

\var lux::desktop_ui::DesktopWindowOptions::width
Initial window width in pixels. Must be positive.

\var lux::desktop_ui::DesktopWindowOptions::height
Initial window height in pixels. Must be positive.

\var lux::desktop_ui::DesktopWindowOptions::fullscreen
Whether the newly created window starts in fullscreen mode.

\var lux::desktop_ui::DesktopWindowOptions::video_effects
The effects the application registers with the window's renderer. **Stability: experimental.** The window keeps
each description that CheckVideoEffect() accepts and whose name is not already taken, and gives them to every
presenter it is attached to. A theme stack that names one of them draws it in the ambient fill; see VideoEffect.
Empty by default.

\class lux::desktop_ui::DesktopWindow
Owns the desktop window, platform event loop and UI wiring for one player. SDL and presenter types remain internal.

\fn static std::unique_ptr<DesktopWindow> lux::desktop_ui::DesktopWindow::Create(umbra::player::Player& player, const DesktopWindowOptions& options)
Creates a desktop host and attaches its owned window to the player's desktop port. Returns null when the window,
or port attachment cannot be created, including when a window is already attached. UI renderer creation occurs
when a video sink is created.

Create, use and destroy the window on the player's control sequence, which must also be the SDL main thread.
The player must remain alive while the window is used. Either may be destroyed first; destroying the window
detaches it, and an existing video sink retains its underlying SDL window until its GPU resources are released.

\fn bool lux::desktop_ui::DesktopWindow::PumpEvents()
Pumps platform events and returns false when the host should stop running. It waits for at most eight milliseconds for an
event. On a platform whose presenter is driven by the display, the refreshes of the window run inside that wait.

\fn bool lux::desktop_ui::DesktopWindow::RenderFrame()
Builds the UI frame when the presenter and UI are ready. With a presenter that blocks in its present call, the frame is
also presented. With a presenter driven by the display, the call sets how many refreshes the window needs and the
presenter presents them from the next display updates; a paused player with an unchanged UI asks for none. Returns
whether the UI is still animating, and false when the presenter or UI is not ready.

\fn bool lux::desktop_ui::DesktopWindow::PlayVast(std::string_view response, std::function<void(std::string_view)> on_error)
Submits an inline VAST response for a linear ad break. Call this on the player's control sequence and continue calling
\c PumpEvents or \c RenderFrame while the creative loads and plays. The window presents it on the content surface.
Content resumes when the break completes, the viewer skips it or an ad fails. The optional callback receives
the provider error code. Copy the code during the callback to keep it. The window releases the callback when
the break ends.

The response can also be a VMAP playlist with inline VAST. The window then keeps the schedule, starts each break
as the content reaches it, gives Player::ad_breaks() and the seek bar their markers and keeps the callback until the
schedule ends, which is when every break has played or the player loads another source. The content's duration must be
known and finite. A break that names an ad tag or a wrapper reports 900 and the content plays on.

Returns true when the scheduler accepts the pod or the playlist. Selection and playback errors go to the callback,
which can run before the call returns. Returns false for malformed XML, an unresolved wrapper, an empty pod, a
playlist without a usable linear break, an active break or schedule, or disabled desktop ads. A later request can start
after the break or schedule finishes.

\fn void lux::desktop_ui::DesktopWindow::ResumeAd()
Call this on the player's control sequence to resume the creative after an explicit pause, such as a click
through to the advertiser.
