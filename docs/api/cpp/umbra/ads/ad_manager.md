\file umbra/ads/ad_manager.h
The optional client-side ad schedule and provider handover contract.

\namespace umbra::ads
Types and interfaces for vendor-neutral ad scheduling.

The API uses C++20 and the installed Penumbra media-time types. Providers return
ad-specific results; failures do not use the content `MediaError` path.

\enum umbra::ads::OffsetKind
The anchor used to resolve an ad break against content duration.

\var umbra::ads::OffsetKind::kStart
The beginning of content, used for pre-roll.

\var umbra::ads::OffsetKind::kEnd
The end of content, used for post-roll.

\var umbra::ads::OffsetKind::kAbsolute
An offset in seconds from the beginning of content.

\var umbra::ads::OffsetKind::kPercentage
A percentage from zero through one hundred of content duration.

\struct umbra::ads::AdOffset
An offset kind and its numeric value. Start and end ignore the value.

\var umbra::ads::AdOffset::kind
The offset anchor.

\var umbra::ads::AdOffset::value
The offset in seconds or percentage, depending on kind.

\struct umbra::ads::Ad
One creative in a pod, including its duration, skip metadata and played state.

\var umbra::ads::Ad::id
The provider's stable creative identifier.

\var umbra::ads::Ad::duration
The creative duration, or unknown when the provider does not know it.

\var umbra::ads::Ad::skippable
Whether the creative can be skipped.

\var umbra::ads::Ad::skip_offset
The elapsed creative time at which skip becomes available.

\var umbra::ads::Ad::played
Whether this creative has completed or was ended by a provider failure.

\var umbra::ads::Ad::click_through_url
The advertiser's page that Learn more opens, or empty when the creative has none. Schedules built from VAST keep
only an absolute `http` or `https` URL here.

\struct umbra::ads::AdPod
A sequence of creatives scheduled as one break.

\var umbra::ads::AdPod::ads
The creatives in playback order.

\var umbra::ads::AdPod::position
The zero-based active creative position.

\var umbra::ads::AdPod::size
The total number of creatives in the pod.

\enum umbra::ads::AdSourceKind
The type of ad response source attached to a break.

\var umbra::ads::AdSourceKind::kInlineVast
An inline VAST document.

\var umbra::ads::AdSourceKind::kAdTagUri
A URI that supplies an ad response.

\struct umbra::ads::AdSource
An inline VAST document or remote ad tag source.

\var umbra::ads::AdSource::kind
The source form.

\var umbra::ads::AdSource::uri
The inline XML or ad tag URI.

\var umbra::ads::AdSource::template_type
The response template expected from an ad tag URI.

\var umbra::ads::AdSource::allow_multiple_ads
Whether the source may return multiple ads.

\var umbra::ads::AdSource::follow_redirects
Whether redirects or wrappers may be followed.

\struct umbra::ads::AdBreakTrackingEvent
A tracking URI associated with an ad break lifecycle event.

\var umbra::ads::AdBreakTrackingEvent::event
The event name, such as `breakStart`, `breakEnd` or `error`.

\var umbra::ads::AdBreakTrackingEvent::uri
The URI dispatched when the event occurs.

\struct umbra::ads::AdBreak
A uniquely identified pod scheduled at a content offset.

\var umbra::ads::AdBreak::id
The stable break identifier.

\var umbra::ads::AdBreak::offset
The position at which the break is scheduled.

\var umbra::ads::AdBreak::scheduled_duration
The manifest or provider supplied break duration when known.

\var umbra::ads::AdBreak::pod
The creatives and playback position for this break.

\var umbra::ads::AdBreak::sources
The inline VAST documents or tag URIs attached to this break.

\var umbra::ads::AdBreak::tracking_events
The break start, break end and error tracking URIs.

\var umbra::ads::AdBreak::restrict_skip
Whether forward seeks and rates above 1 are rejected while the break plays (HLS `X-RESTRICT=SKIP`).

\var umbra::ads::AdBreak::restrict_jump
Whether a seek past the break must play it first, whatever the seek policy selects (HLS `X-RESTRICT=JUMP`).

\var umbra::ads::AdBreak::timeline_occupies
Whether the seek bar draws the break as a point or as a range (HLS `X-TIMELINE-OCCUPIES`).

\var umbra::ads::AdBreak::timeline_style
Whether the seek bar highlights the break or draws it as primary content (HLS `X-TIMELINE-STYLE`).

\var umbra::ads::AdBreak::played
Whether the break has finished or was skipped by the seek policy.

\enum umbra::ads::TimelineOccupies
How a break appears on the seek bar.

\var umbra::ads::TimelineOccupies::kPoint
Draw a marker at the break start.

\var umbra::ads::TimelineOccupies::kRange
Draw the span from the break start for its duration.

\enum umbra::ads::TimelineStyle
The emphasis of a break on the seek bar.

\var umbra::ads::TimelineStyle::kHighlight
Draw the break as an overlay on the content.

\var umbra::ads::TimelineStyle::kPrimary
Draw the break as part of the primary timeline.

\enum umbra::ads::RestrictionKind
The action refused by an ad restriction.

\var umbra::ads::RestrictionKind::kSeekDuringAd
A forward seek during a skip-restricted ad.

\var umbra::ads::RestrictionKind::kRateDuringAd
A rate above 1 during a skip-restricted ad.

\struct umbra::ads::AdRestrictionEvent
The typed event reported when a restriction refuses a seek or rate change.

\var umbra::ads::AdRestrictionEvent::kind
The refused action.

\var umbra::ads::AdRestrictionEvent::break_id
The restricted break that is playing.

\var umbra::ads::AdRestrictionEvent::ad_id
The restricted ad that is playing, or empty between ads.

\struct umbra::ads::SeekOutcome
The result of a seek request.

\var umbra::ads::SeekOutcome::accepted
Whether the seek was applied. A refused seek leaves content and the active break unchanged.

\var umbra::ads::SeekOutcome::queued_break_ids
The identifiers of the breaks that will play before content continues at the target, in play order.

\struct umbra::ads::AdMarker
A seek-bar marker for one scheduled break.

\var umbra::ads::AdMarker::break_id
The break identifier.

\var umbra::ads::AdMarker::start
The content time at which the break starts.

\var umbra::ads::AdMarker::duration
The span to draw for a range marker. Unknown for a point marker, or for a range whose duration is not known.

\var umbra::ads::AdMarker::occupies
Whether to draw a point or a range.

\var umbra::ads::AdMarker::style
The marker emphasis.

\var umbra::ads::AdMarker::played
Whether the break has finished or was skipped.

\enum umbra::ads::SeekPolicy
The snapback behaviour for breaks crossed by a forward seek.

\var umbra::ads::SeekPolicy::kLast
Play the last crossed break.

\var umbra::ads::SeekPolicy::kAll
Play every crossed break in schedule order.

\var umbra::ads::SeekPolicy::kNone
Skip every crossed break.

\enum umbra::ads::ProviderStage
The provider lifecycle stage where an ad error occurred.

\var umbra::ads::ProviderStage::kPrepare
The provider failed while preparing a pod.

\var umbra::ads::ProviderStage::kStart
The provider failed while starting a creative.

\var umbra::ads::ProviderStage::kAdvance
The provider failed while reporting playback progress.

\var umbra::ads::ProviderStage::kTimeout
The provider did not advance before its configured timeout.

\struct umbra::ads::ContentSnapshot
The content position and selected tracks saved before an ad break.

\var umbra::ads::ContentSnapshot::position
The content media time to restore after the break.

\var umbra::ads::ContentSnapshot::selected_tracks
The selected content track identifiers to restore after the break.

\struct umbra::ads::AdErrorEvent
An error reported on the ad event path.

\var umbra::ads::AdErrorEvent::break_id
The break that encountered an error.

\var umbra::ads::AdErrorEvent::ad_id
The creative that encountered an error, if one had started.

\var umbra::ads::AdErrorEvent::code
The catalogue classification `ErrorCode::kAdsUnavailable`. It stays on the ad event path and is not converted to `MediaError`.

\var umbra::ads::AdErrorEvent::stage
The provider lifecycle stage where the error occurred.

\var umbra::ads::AdErrorEvent::provider_code
The provider's error code, when supplied.

\var umbra::ads::AdErrorEvent::message
The provider's diagnostic message.

\struct umbra::ads::ProviderResult
The outcome of preparing or starting a creative.

\var umbra::ads::ProviderResult::ok
Whether the provider operation succeeded.

\var umbra::ads::ProviderResult::provider_code
The provider's error code when the operation failed.

\var umbra::ads::ProviderResult::message
The provider's error message when the operation failed.

\struct umbra::ads::ProviderProgress
The outcome of one provider progress update.

\var umbra::ads::ProviderProgress::ok
Whether the progress request succeeded.

\var umbra::ads::ProviderProgress::complete
Whether the active creative completed.

\var umbra::ads::ProviderProgress::provider_code
The provider's error code when the progress request failed.

\var umbra::ads::ProviderProgress::message
The provider's error message when the progress request failed.

\struct umbra::ads::ProviderMediaProgress
One poll of a creative whose provider uses a media-progress timeout.

\var umbra::ads::ProviderMediaProgress::progress
The completion or error result from the same poll.

\var umbra::ads::ProviderMediaProgress::media_time
The elapsed playback time of this creative, or unknown while no media time is available.
With the media watchdog, a finite position beyond the creative's previous maximum counts as progress.

\var umbra::ads::ProviderMediaProgress::paused
Whether an explicit pause is in effect. The media watchdog suspends expiry during a pause.
A buffering stall still counts towards the timeout.

\var umbra::ads::ProviderMediaProgress::resumed
True on the first poll after an explicit resume. This gives the creative a fresh timeout
even when the pause and resume both happened between polls.

\struct umbra::ads::ScheduleResult
The outcome of validating and installing a break schedule.

\var umbra::ads::ScheduleResult::ok
Whether the schedule was accepted.

\var umbra::ads::ScheduleResult::message
The validation message when the schedule was rejected.

\class umbra::ads::ContentController
The manager's interface to content playback. The manager alone calls pause,
snapshot, seek, resume and deferred ended operations around ad breaks.

\fn virtual void umbra::ads::ContentController::BeginContent()
Starts content after any pre-roll has finished.

\fn virtual umbra::ads::ContentSnapshot umbra::ads::ContentController::Snapshot() const
Captures the content position and selected tracks.

\fn virtual void umbra::ads::ContentController::PauseContent()
Pauses content for an ad break.

\fn virtual void umbra::ads::ContentController::SeekContent(penumbra::MediaTime position)
Seeks content before snapback ads play.

\fn virtual void umbra::ads::ContentController::ResumeContent(const ContentSnapshot& snapshot)
Restores content at the saved position with the saved selected tracks.

\fn virtual void umbra::ads::ContentController::DispatchEnded()
Dispatches the content ended notification after post-rolls finish.

\class umbra::ads::AdProvider
The provider lifecycle used by the scheduler.

\fn virtual ProviderResult umbra::ads::AdProvider::Prepare(const AdBreak& ad_break)
Prepares the pod. Failure ends the break and restores content.

\fn virtual ProviderResult umbra::ads::AdProvider::Start(const Ad& ad)
Starts one creative. Failure ends the break and restores content.

\fn virtual ProviderProgress umbra::ads::AdProvider::Advance(penumbra::MediaTime now)
Reports provider progress using the supplied media-clock time.

\fn virtual ProviderResult umbra::ads::AdProvider::StartScheduledAd(const AdBreak& ad_break, std::size_t pod_index)
Starts the creative at the zero-based index in this scheduled break. The default checks
the index and calls \c Start with the selected creative.

\fn virtual std::optional<ProviderMediaProgress> umbra::ads::AdProvider::AdvanceMedia(penumbra::MediaTime now)
Polls a creative that uses a media-progress timeout. Return a sample on every tick, including
buffering, completion and failure. The default returns an empty optional without polling. In that
case the scheduler checks the fixed deadline before calling \c Advance.

\struct umbra::ads::AdManagerOptions
Configuration for seek snapback, replay and provider timeout.

\var umbra::ads::AdManagerOptions::seek_policy
The policy used when a forward seek crosses several breaks.

\var umbra::ads::AdManagerOptions::replay_played_breaks
Whether completed or skipped breaks can be selected again.

\var umbra::ads::AdManagerOptions::provider_timeout
The time allowed for each creative. By default the scheduler checks the deadline before
polling. With the media watchdog it polls first, renewing the deadline on playback
progress or explicit resume and accepting completion at expiry.

\var umbra::ads::AdManagerOptions::prefetch_lead
The content time before a break when its source should be requested. Initialise
it from `ads.prefetch_lead_ms` when applying settings.

\var umbra::ads::AdManagerOptions::on_prefetch
The callback used to request sources when they enter the prefetch window.

\var umbra::ads::AdManagerOptions::on_restriction
The callback that receives the typed event when a restriction refuses a seek or rate change.

\var umbra::ads::AdManagerOptions::on_tracking_event
The callback used to dispatch the event name and matching break tracking URI.

\var umbra::ads::AdManagerOptions::on_break_progress
The callback that receives the playing break and the time into it when the break starts and on each tick while it plays.
Providers using the media watchdog report the accumulated creative playback time across the pod.
The scheduler reports the final sample with the creative's pod position before starting the next
creative or ending the break.

\var umbra::ads::AdManagerOptions::on_break_end
The callback that receives the break when it finishes or fails, before the content resumes.

\class umbra::ads::AdManager
Schedules pre-roll, mid-roll and post-roll breaks and coordinates content handover.

\fn umbra::ads::AdManager::AdManager(AdManagerOptions options, ContentController& content, AdProvider& provider, std::function<void(const AdErrorEvent&)> on_ad_error)
Creates a scheduler over a content controller and one provider.

\fn umbra::ads::AdManager::~AdManager()
Destroys the scheduler.

\fn ScheduleResult umbra::ads::AdManager::SetBreaks(std::vector<AdBreak> breaks, penumbra::TimeDelta content_duration)
Validates break identifiers and offsets, resolves cue points, and installs the schedule.
The manager rejects replacement while a break is active or content start is
pending. The existing schedule and playback remain unchanged.

\fn void umbra::ads::AdManager::StartContent(penumbra::MediaTime now)
Starts content after any pre-roll break.

\fn void umbra::ads::AdManager::OnContentTime(penumbra::MediaTime previous, penumbra::MediaTime current, penumbra::MediaTime now)
Starts pending mid-rolls crossed by the content clock.

\fn SeekOutcome umbra::ads::AdManager::Seek(penumbra::MediaTime previous, penumbra::MediaTime target, penumbra::MediaTime now)
Seeks content, applies the configured snapback policy to crossed breaks and always queues crossed breaks that restrict jumping. A forward seek during a skip-restricted ad is refused with a typed event.

\fn bool umbra::ads::AdManager::AllowRate(double rate)
Returns whether a playback rate may apply. A rate above 1 is refused with a typed event during a skip-restricted ad.

\fn void umbra::ads::AdManager::ContentEnded(penumbra::MediaTime now)
Schedules post-rolls and defers the content ended notification.

\fn void umbra::ads::AdManager::Tick(penumbra::MediaTime now)
Advances provider state and checks its timeout against the supplied media clock.
A callback can poll a creative after its start returns and its previous sample has been processed.
Earlier calls leave that creative in its current state.

\fn bool umbra::ads::AdManager::InAdBreak() const
Returns whether a client-side break is active.

\fn bool umbra::ads::AdManager::EndedPending() const
Returns whether the ended notification is waiting for post-roll completion.

\fn std::vector<penumbra::MediaTime> umbra::ads::AdManager::CuePoints() const
Returns resolved cue points for seek-bar markers.

\fn std::vector<AdMarker> umbra::ads::AdManager::Markers() const
Returns one seek-bar marker per scheduled break, in schedule order.

\fn std::optional<penumbra::MediaTime> umbra::ads::ResolveOffset(const AdOffset& offset, penumbra::TimeDelta content_duration)
Resolves a supported offset against finite content duration, or returns empty for invalid input.
