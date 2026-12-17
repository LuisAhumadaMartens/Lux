\file umbra/player/ad_breaks.h
Ad breaks on the presentation timeline.

These types carry the ad-break table that
[ADR-0048](../../../../adr/0048-map-ad-timelines-explicitly-and-split-current-time-by-ad-model.md) introduces. Times
are in seconds. They are experimental extensions with no HTML counterpart.

\struct umbra::player::StitchedAdBreak
An ad break stitched into the stream, as a DAI provider or the app's cue points describe it.

\var umbra::player::StitchedAdBreak::id
The identifier of the break, as the provider or the cue point names it.

\var umbra::player::StitchedAdBreak::start
The start of the break in stream time, which is the time `currentTime` reports for a stitched stream.

\var umbra::player::StitchedAdBreak::duration
The length of the break in seconds.

\struct umbra::player::AdBreakInfo
An ad break as Player::ad_breaks() and Player::current_ad_break() report it.

\var umbra::player::AdBreakInfo::id
The identifier of the break.

\var umbra::player::AdBreakInfo::start
The start of the break in presentation time.

\var umbra::player::AdBreakInfo::end
The end of the break in presentation time.

\var umbra::player::AdBreakInfo::content_start
The content time reported while the break plays. Content time stays there until the break ends.

\var umbra::player::AdBreakInfo::content_resume
The content time at which content continues after the break. It equals `content_start` for a stitched break.

\fn bool umbra::player::AdBreakInfo::operator==(const AdBreakInfo&, const AdBreakInfo&)
Compares every member.
