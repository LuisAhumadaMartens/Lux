\file umbra/player/text_track.h
Public cue and timed-text-track types.

`TextTrack` stores cues in start-time order and uses half-open active intervals. `Player` refreshes active cues after
seeks, when `current_time()` is read and before `DispatchEvents()` delivers queued work. Track-list listeners receive
addtrack or removetrack followed by change.

\enum umbra::player::TextTrackKind
The HTML text-track category. Values are subtitles, captions, descriptions, chapters and metadata.

\var umbra::player::TextTrackKind::kSubtitles
Subtitles containing dialogue or translation.

\var umbra::player::TextTrackKind::kCaptions
Captions containing dialogue and relevant sound information.

\var umbra::player::TextTrackKind::kDescriptions
Descriptions of visual information.

\var umbra::player::TextTrackKind::kChapters
Chapter navigation cues.

\var umbra::player::TextTrackKind::kMetadata
Application-defined timed metadata.

\enum umbra::player::TextTrackMode
Controls whether a track is disabled, updates cues without presentation, or is selected for presentation.

\var umbra::player::TextTrackMode::kDisabled
Track is excluded from active-cue computation.

\var umbra::player::TextTrackMode::kHidden
Track computes active cues without presentation.

\var umbra::player::TextTrackMode::kShowing
Track is selected for presentation.

\enum umbra::player::TextTrackListEventType
Identifies an addtrack, removetrack or change notification.

\var umbra::player::TextTrackListEventType::kAddTrack
A track was added.

\var umbra::player::TextTrackListEventType::kRemoveTrack
A track was removed.

\var umbra::player::TextTrackListEventType::kChange
The track list changed.

\enum umbra::player::AssCuePlacement
Identifies ASS/SSA cue placement independently of percentage-based placement in other formats.

\var umbra::player::AssCuePlacement::kNotAss
The cue does not use ASS/SSA placement.

\var umbra::player::AssCuePlacement::kAligned
The cue uses ASS/SSA alignment without an explicit valid position.

\var umbra::player::AssCuePlacement::kPositioned
The cue has an explicit valid ASS/SSA `\pos` position.

\enum umbra::player::CueRegionMode
Says how a renderer lays out a cue that belongs to a region whose geometry the cue carries.

\var umbra::player::CueRegionMode::kPlaced
The cue is placed by its own line, position and size settings. Any region box on the cue only describes a background.

\var umbra::player::CueRegionMode::kStacked
The cue joins the cues of its region in a box described by the cue's region rectangle. The box is as wide as the
region, cues stack from its bottom edge in start-time order and whatever overflows the region is clipped.

\var umbra::player::CueRegionMode::kScrollUp
As `kStacked`, and the older cues of the region move up over 0.433 seconds when a newer cue starts.

\enum umbra::player::TextEmphasisStyle
Style of a text emphasis mark, as TTML `tts:textEmphasis` names it.

\var umbra::player::TextEmphasisStyle::kNone
The run carries no emphasis mark.

\var umbra::player::TextEmphasisStyle::kAuto
The renderer chooses the mark from the writing mode.

\var umbra::player::TextEmphasisStyle::kFilled
A filled mark.

\var umbra::player::TextEmphasisStyle::kOpen
An open mark.

\enum umbra::player::TextEmphasisSymbol
Shape of a filled or open emphasis mark.

\var umbra::player::TextEmphasisSymbol::kCircle
A circle.

\var umbra::player::TextEmphasisSymbol::kDot
A dot.

\var umbra::player::TextEmphasisSymbol::kSesame
A sesame.

\enum umbra::player::TextEmphasisPosition
Side of the text that carries the emphasis mark.

\var umbra::player::TextEmphasisPosition::kOutside
The outer side of the text block.

\var umbra::player::TextEmphasisPosition::kBefore
Before the line in block order.

\var umbra::player::TextEmphasisPosition::kAfter
After the line in block order.

\struct umbra::player::TextEmphasis
The emphasis mark of a run of text.

\var umbra::player::TextEmphasis::style
Style of the mark; `kNone` means that there is none, whatever the other members hold.

\var umbra::player::TextEmphasis::symbol
Shape of the mark.

\var umbra::player::TextEmphasis::position
Side of the text that carries the mark.

\var umbra::player::TextEmphasis::color_argb
Colour of the mark as ARGB, used when `has_color` is set.

\var umbra::player::TextEmphasis::has_color
Whether the mark has its own colour; otherwise it takes the text colour.

\struct umbra::player::StyledTextRun
A cue text segment with voice, language and author emphasis.

\var umbra::player::StyledTextRun::text
Text content of the run.

\var umbra::player::StyledTextRun::voice
Voice annotation, when available.

\var umbra::player::StyledTextRun::language
Language tag for the run.

\var umbra::player::StyledTextRun::classes
WebVTT class names applied to the run.

\var umbra::player::StyledTextRun::timestamp
The cue-relative text timestamp in seconds when present.

\var umbra::player::StyledTextRun::has_timestamp
Whether the run follows a WebVTT text timestamp tag.

\var umbra::player::StyledTextRun::bold
Whether the run is bold.

\var umbra::player::StyledTextRun::italic
Whether the run is italic.

\var umbra::player::StyledTextRun::underline
Whether the run is underlined.

\var umbra::player::StyledTextRun::font_family
Author font family requested by the cue source.

\var umbra::player::StyledTextRun::font_size
Author font size in the cue source's layout units. For TTML cues the unit is a percentage of the video rectangle height, as set by `TextCue::font_size_basis_height`.

\var umbra::player::StyledTextRun::foreground_argb
Run foreground colour in ARGB order.

\var umbra::player::StyledTextRun::has_foreground_color
Whether the source supplied a foreground colour.

\var umbra::player::StyledTextRun::background_argb
Run background colour in ARGB order, composited over any enclosing author backgrounds.

\var umbra::player::StyledTextRun::has_background_color
Whether the source supplied a background colour for the run; an authored transparent background counts.

\var umbra::player::StyledTextRun::color
Author colour from supported SubRip font tags, when present.

\var umbra::player::StyledTextRun::emphasis
Emphasis mark of the run. TTML cues take it from `tts:textEmphasis`. It is the last member, so existing positional
initialisers keep their field order; the run grows, so rebuild every C++ component that exchanges cues with the library.

\struct umbra::player::TextCue
A positioned text cue with timed interval, styled runs, direction and ruby annotation.
The trailing `vertical_growing_right` and `region_mode` members default to `false` and `CueRegionMode::kPlaced`. Existing positional initialisers keep their
field order. A structured binding that lists every member needs one more name. No earlier member moves, but the
cue grows by one alignment unit when `vertical_growing_right` is added: `sizeof(TextCue)` goes from 296 to 304
bytes on macOS arm64, and `region_mode` fits in the padding that follows it. `AddCue` takes a
cue by value, and `cues()` returns a vector whose stride is that size, so a component built against the earlier
header would write and read cues of the wrong size. The C++ API is source-compatible only: when updating to a
header that adds a member, rebuild the library and every C++ component that exchanges cues with it.

\include use_text_cues.cc

\var umbra::player::TextCue::id
Cue identity within its track.

\var umbra::player::TextCue::start_time
Inclusive start time in seconds.

\var umbra::player::TextCue::end_time
Exclusive end time in seconds.

\var umbra::player::TextCue::runs
Styled text runs in reading order.

\var umbra::player::TextCue::region
Region identifier, when supplied by the source format.

\var umbra::player::TextCue::line
Line position.

\var umbra::player::TextCue::position
Inline position as a percentage.

\var umbra::player::TextCue::size
Requested cue box size as a percentage. WebVTT retains the authored size or its default of 100.

\var umbra::player::TextCue::alignment
Block alignment from WebVTT cue settings.

\var umbra::player::TextCue::position_alignment
Inline position alignment from WebVTT cue settings. For a midpoint without a
position alignment suffix, the parser preserves the cue's edge alignment at
that midpoint, including the automatic position with `align:start` or
`align:end`.

\var umbra::player::TextCue::line_alignment
Line alignment from WebVTT cue settings.

\var umbra::player::TextCue::snap_to_lines
Whether the cue line is measured in line units rather than a percentage.

\var umbra::player::TextCue::line_auto
Whether the source left the line to the renderer. An automatic cue sits on the last line of the frame. Defaults to `true`; the WebVTT parser clears it when a cue sets `line`.

\var umbra::player::TextCue::ass_placement
ASS/SSA placement mode. Defaults to `kNotAss`; the parser sets it for ASS/SSA cues.

\var umbra::player::TextCue::ass_script_height
Height of the ASS/SSA script layout in script units (`PlayResY`), the unit of every run `font_size` in an ASS/SSA cue. Zero for other cue sources, whose run sizes are in renderer pixels. A renderer scales run sizes by the height of the video rectangle divided by this value.

\var umbra::player::TextCue::font_size_basis_height
Height, in the units of every run `font_size` in this cue, of the video rectangle the cue is laid out against. A renderer scales each run size by the height of the video rectangle divided by this value. Zero means run sizes are in renderer pixels. The TTML parser sets it to 100, so run sizes are percentages of the frame height, when any run carries an authored font size.

\var umbra::player::TextCue::fade_in_seconds
Fade-in duration in seconds when supplied by the source format.

\var umbra::player::TextCue::fade_out_seconds
Fade-out duration in seconds when supplied by the source format.

\var umbra::player::TextCue::vertical
Whether the cue uses vertical writing.

\var umbra::player::TextCue::vertical_growing_right
Whether the lines of a vertical cue progress from left to right, as WebVTT `vertical:lr` and TTML `tblr` ask.
Lines progress from right to left when it is false. It has no effect unless `vertical` is set.

\var umbra::player::TextCue::region_mode
How a renderer lays out the cue within its region. WebVTT sets `kStacked` or `kScrollUp` on a cue that names a defined
`REGION` and has automatic line, a size of 100 percent and horizontal writing, and then fills the `region_*_percent`
members with the region rectangle in percent of the safe area: the width from `width`, the height as six percent per
line of `lines`, and the origin from the viewport and region anchors. Other cues keep `kPlaced`. The C ABI styled cue
does not carry region geometry, so a cue added or read back through it is always `kPlaced`.

\var umbra::player::TextCue::shear_percent
Slant of the cue's block as a percentage from -100 to 100, or 0 for none. TTML cues take it from `tts:shear`. It is the
last member, so existing positional initialisers keep their field order.

\var umbra::player::TextCue::size_is_region_extent
Whether `size` came from a region extent rather than a cue setting. A vertical cue with this flag has its size along
the vertical inline axis, which a horizontal-only renderer cannot apply as a wrap width.

\var umbra::player::TextCue::right_to_left
Whether text direction is right to left. WebVTT infers the cue's base
direction from its parsed text.

\var umbra::player::TextCue::constrain_size_to_anchor
Whether the inline box must fit the space available at its anchor on percentage
lines. WebVTT sets this flag. It defaults to false so manually constructed
percentage-line cues retain their placement. Snapped cues always fit the anchor.

\var umbra::player::TextCue::ruby_annotation
Ruby annotation associated with the cue.

\var umbra::player::TextCue::line_height
Author line pitch of the cue in the units of `font_size_basis_height`, so a renderer scales it by the height of the video rectangle divided by that value. Zero means the renderer's normal line height. The TTML parser sets it from `tts:lineHeight` and sets `font_size_basis_height` to 100 when it does.

\var umbra::player::TextCue::has_region_box
Whether the cue's region is a rectangle the source defined. The four `region_*_percent` members are meaningful only when this is set. The TTML parser sets it for every cue assigned to a region that the document declares.

\var umbra::player::TextCue::region_x_percent
Left edge of the region rectangle as a percentage of the video rectangle width.

\var umbra::player::TextCue::region_y_percent
Top edge of the region rectangle as a percentage of the video rectangle height.

\var umbra::player::TextCue::region_width_percent
Width of the region rectangle as a percentage of the video rectangle width, clipped to the video rectangle.

\var umbra::player::TextCue::region_height_percent
Height of the region rectangle as a percentage of the video rectangle height, clipped to the video rectangle.

\var umbra::player::TextCue::has_region_background
Whether the region paints a background behind its cues. It is never set for a fully transparent background.

\var umbra::player::TextCue::region_background_argb
Region background colour in ARGB order, with the region's opacity already applied to its alpha. A renderer paints it over the region rectangle, beneath the cue text and run backgrounds.

\struct umbra::player::BitmapCue
An RGBA bitmap cue with timed interval and dimensions.

\var umbra::player::BitmapCue::id
Cue identity within its track.

\var umbra::player::BitmapCue::start_time
Inclusive start time in seconds.

\var umbra::player::BitmapCue::end_time
Exclusive end time in seconds.

\var umbra::player::BitmapCue::rgba
RGBA pixel payload.

\var umbra::player::BitmapCue::width
Bitmap width in pixels.

\var umbra::player::BitmapCue::height
Bitmap height in pixels.

\var umbra::player::BitmapCue::has_region
True when the cue carries the display region its bitmap fills.

\var umbra::player::BitmapCue::region_x_percent
Left edge of the region as a percentage of the display width.

\var umbra::player::BitmapCue::region_y_percent
Top edge of the region as a percentage of the display height.

\var umbra::player::BitmapCue::region_width_percent
Region width as a percentage of the display width.

\var umbra::player::BitmapCue::region_height_percent
Region height as a percentage of the display height.

\var umbra::player::BitmapCue::root_aspect_ratio
Width divided by height of the root container that the region percentages refer to, or zero when the document gives
none and the container is the whole video area.

\typedef umbra::player::SharedBitmapCue
Shared, immutable bitmap cue returned by `TextTrack::ActiveBitmapCues`.

\class umbra::player::TextTrack
Owns text and bitmap cues, computes active cues and emits cue-change notifications.

\fn umbra::player::TextTrack::TextTrack(TextTrackKind kind, std::string label, std::string language, size_t memory_budget_bytes)
Creates a track with the supplied metadata and per-track retained-payload budget.

\fn TextTrackKind umbra::player::TextTrack::kind() const
Returns the track category.

\fn const std::string& umbra::player::TextTrack::label() const
Returns the display label.

\fn const std::string& umbra::player::TextTrack::language() const
Returns the BCP 47 language tag.

\fn const std::string& umbra::player::TextTrack::id() const
Returns the unique track identifier.

\fn TextTrackMode umbra::player::TextTrack::mode() const
Returns the current mode.

\fn void umbra::player::TextTrack::set_mode(TextTrackMode mode)
Changes the mode and notifies when the active-cue set changes. A different mode also fires `change` once on each list holding the track; setting the current mode again fires nothing.

\fn bool umbra::player::TextTrack::LoadSubRip(std::string bytes, std::string fallback_encoding, bool auto_detect)
Parses and stores a SubRip source using the built-in encodings. Returns false if decoding fails or the cues exceed the track memory budget.

\fn bool umbra::player::TextTrack::LoadSubRipWithConverter(std::string bytes, std::string fallback_encoding, bool auto_detect, std::shared_ptr<const penumbra::SubtitleCharsetConverter> charset_converter)
Parses and stores a SubRip source, replacing the track's current cues. `charset_converter` converts Shift_JIS and GB18030; the player passes its port's converter, and the track keeps it for `SetEncodingOverride`. Without one, those two encodings are neither detected nor accepted. Returns false when decoding fails or the cue memory budget is exceeded.

\fn bool umbra::player::TextTrack::SetEncodingOverride(std::string encoding)
Re-decodes the retained SubRip source with the supplied character encoding without loading the source again. An empty name restores the original decoding policy. Returns false if the track has no SubRip source, conversion fails or the new cues exceed the memory budget. On failure the track keeps its current cues and encoding.

\fn const std::string& umbra::player::TextTrack::TextEncoding() const
Returns the encoding selected for the current SubRip cues, or an empty string before a SubRip source is loaded.

\fn double umbra::player::TextTrack::TextEncodingConfidence() const
Returns the parser confidence for the selected encoding, between zero and one.

\fn bool umbra::player::TextTrack::AddCue(TextCue cue)
Adds and orders a cue, evicting expired cues if needed. Returns false for invalid times or when the budget cannot hold it.

\fn bool umbra::player::TextTrack::AddBitmapCue(BitmapCue cue)
Adds and orders a bitmap cue, evicting expired cues if needed. Returns false for invalid times, dimensions or budget.

\fn void umbra::player::TextTrack::RemoveCue(uint64_t id)
Removes a text or bitmap cue with the identifier.

\fn void umbra::player::TextTrack::Update(double media_time)
Recomputes active cues at the media time and notifies once when their identities change.

\fn std::vector<TextCue> umbra::player::TextTrack::cues() const
Returns text cues in start-time order.

\fn std::vector<TextCue> umbra::player::TextTrack::active_cues() const
Returns active text cues in start-time order.

\fn size_t umbra::player::TextTrack::CueCount() const
Returns the number of text cues held by the track without allocating.

\fn const TextCue* umbra::player::TextTrack::CueAt(size_t index) const
Borrows a text cue in start-time order without allocating, or returns null for an out-of-range index.

The track retains ownership. The pointer must not be retained across track mutations or destruction.

\fn size_t umbra::player::TextTrack::ActiveCueCount() const
Returns the number of active text cues without allocating.

\fn const TextCue* umbra::player::TextTrack::ActiveCueAt(size_t index) const
Borrows an active text cue in start-time order without allocating, or returns null for an out-of-range index.

The track retains ownership. The pointer must not be retained across track mutations or destruction.

\fn std::vector<BitmapCue> umbra::player::TextTrack::bitmap_cues() const
Returns copies of the bitmap cues in start-time order.

\fn std::vector<SharedBitmapCue> umbra::player::TextTrack::ActiveBitmapCues(double media_time) const
Returns the bitmap cues whose interval contains `media_time`, in start-time order, without copying their pixels.

The returned cues are immutable and stay valid after the track drops or replaces them.

\fn size_t umbra::player::TextTrack::memory_usage_bytes() const
Returns the estimated retained cue storage.

\fn size_t umbra::player::TextTrack::MemoryBudgetBytes() const
Returns the limit on retained cue storage that the track was created with. A cue larger than the limit is refused.

\fn Subscription umbra::player::TextTrack::AddCueChangeListener(std::function<void()> listener)
Registers a listener invoked when the active-cue identities change.

\class umbra::player::TextTrackList
Ordered collection of shared text tracks.

\fn size_t umbra::player::TextTrackList::length() const
Returns the number of tracks.

\fn std::shared_ptr<TextTrack> umbra::player::TextTrackList::item(size_t index) const
Returns the indexed track or null when out of range.

\fn void umbra::player::TextTrackList::Add(std::shared_ptr<TextTrack> track)
Adds a non-null track and notifies list listeners.

\fn bool umbra::player::TextTrackList::Remove(const std::string& id)
Removes the matching track and returns whether one was found.

\fn Subscription umbra::player::TextTrackList::AddChangeListener(std::function<void()> listener)
Registers a listener for list changes.

\fn Subscription umbra::player::TextTrackList::AddEventListener(std::function<void(TextTrackListEventType)> listener)
Registers a listener for addtrack, removetrack and change events, in that order for each operation.
