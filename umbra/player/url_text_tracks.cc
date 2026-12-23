#include "umbra/player/url_text_tracks.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "penumbra/interface/url_player_types.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"

namespace umbra::player::internal {

UrlTextTracks::UrlTextTracks(TextTrackList& tracks, Select select)
    : tracks_(&tracks), select_(std::move(select)) {}

UrlTextTracks::~UrlTextTracks() {
  for (const Entry& entry : entries_) {
    TextTrackModeObserver::Set(*entry.track, {});
  }
}

void UrlTextTracks::Sync(const std::vector<penumbra::UrlTrack>& reported,
                         size_t cue_budget_bytes) {
  const uint64_t cleared = clears_;
  std::vector<std::shared_ptr<TextTrack>> removed;
  std::erase_if(entries_, [&reported, &removed](const Entry& entry) {
    if (std::ranges::any_of(reported,
                            [&entry](const penumbra::UrlTrack& track) {
                              return Describes(entry, track);
                            })) {
      return false;
    }
    removed.push_back(entry.track);
    return true;
  });
  for (const std::shared_ptr<TextTrack>& track : removed) {
    TextTrackModeObserver::Set(*track, {});
    tracks_->Remove(track->id());
  }
  if (cleared != clears_) {
    return;
  }
  FollowPlatform(reported);
  if (cleared != clears_) {
    return;
  }
  std::vector<std::shared_ptr<TextTrack>> added;
  for (const penumbra::UrlTrack& track : reported) {
    if (std::ranges::find(entries_, track.id, &Entry::id) != entries_.end()) {
      continue;
    }
    Entry entry{.id = track.id,
                .label = track.label,
                .language = track.language,
                .descriptive = track.descriptive,
                .platform_selected = track.selected,
                .mode = TextTrackMode::kDisabled,
                .track = std::make_shared<TextTrack>(
                    track.descriptive ? TextTrackKind::kDescriptions
                                      : TextTrackKind::kSubtitles,
                    track.label, track.language, cue_budget_bytes)};
    if (Rendered(entry)) {
      Apply(entry, TextTrackMode::kShowing);
    }
    TextTrackModeObserver::Set(*entry.track,
                               [this, added_track = entry.track.get()] {
                                 OnModeChanged(added_track);
                               });
    added.push_back(entry.track);
    entries_.push_back(std::move(entry));
  }
  for (const std::shared_ptr<TextTrack>& track : added) {
    if (Find(track.get()) != nullptr) {
      tracks_->Add(track);
    }
  }
}

void UrlTextTracks::Clear() {
  ++clears_;
  ++revision_;
  const std::vector<Entry> removed = std::exchange(entries_, {});
  chosen_.clear();
  viewer_chose_ = false;
  for (const Entry& entry : removed) {
    TextTrackModeObserver::Set(*entry.track, {});
  }
  for (const Entry& entry : removed) {
    tracks_->Remove(entry.track->id());
  }
}

bool UrlTextTracks::Describes(const Entry& entry,
                              const penumbra::UrlTrack& track) {
  return entry.id == track.id && entry.label == track.label &&
         entry.language == track.language &&
         entry.descriptive == track.descriptive;
}

bool UrlTextTracks::Rendered(const Entry& entry) const {
  return viewer_chose_ ? entry.id == chosen_ : entry.platform_selected;
}

UrlTextTracks::Entry* UrlTextTracks::Find(const TextTrack* track) {
  const auto found = std::ranges::find_if(
      entries_,
      [track](const Entry& entry) { return entry.track.get() == track; });
  return found == entries_.end() ? nullptr : &*found;
}

std::vector<std::shared_ptr<TextTrack>> UrlTextTracks::Listed() const {
  std::vector<std::shared_ptr<TextTrack>> listed;
  listed.reserve(entries_.size());
  for (const Entry& entry : entries_) {
    listed.push_back(entry.track);
  }
  return listed;
}

void UrlTextTracks::Apply(Entry& entry, TextTrackMode mode) {
  entry.mode = mode;
  const std::shared_ptr<TextTrack> track = entry.track;
  track->set_mode(mode);
}

void UrlTextTracks::FollowPlatform(
    const std::vector<penumbra::UrlTrack>& reported) {
  if (viewer_chose_) {
    return;
  }
  const uint64_t revision = revision_;
  const std::vector<std::shared_ptr<TextTrack>> listed = Listed();
  for (const bool selecting : {false, true}) {
    for (const std::shared_ptr<TextTrack>& track : listed) {
      if (revision != revision_) {
        return;
      }
      Entry* const entry = Find(track.get());
      if (entry == nullptr) {
        continue;
      }
      const auto found =
          std::ranges::find(reported, entry->id, &penumbra::UrlTrack::id);
      if (found == reported.end() || found->selected != selecting ||
          entry->platform_selected == selecting) {
        continue;
      }
      entry->platform_selected = selecting;
      if (selecting) {
        Apply(*entry, TextTrackMode::kShowing);
      } else if (entry->mode == TextTrackMode::kShowing) {
        Apply(*entry, TextTrackMode::kDisabled);
      }
    }
  }
}

void UrlTextTracks::OnModeChanged(const TextTrack* track) {
  Entry* const entry = Find(track);
  if (entry == nullptr || entry->track->mode() == entry->mode) {
    return;
  }
  const TextTrackMode previous =
      std::exchange(entry->mode, entry->track->mode());
  const bool wanted = entry->mode == TextTrackMode::kShowing;
  if (wanted == Rendered(*entry)) {
    return;
  }
  std::string request = wanted ? entry->id : std::string();
  if (!select_(request)) {
    Apply(*entry, previous);
    return;
  }
  viewer_chose_ = true;
  chosen_ = std::move(request);
  const uint64_t choice = ++revision_;
  if (!wanted) {
    return;
  }
  for (const std::shared_ptr<TextTrack>& other : Listed()) {
    if (choice != revision_) {
      return;
    }
    Entry* const shown = Find(other.get());
    if (shown != nullptr && other.get() != track &&
        shown->mode == TextTrackMode::kShowing) {
      Apply(*shown, TextTrackMode::kDisabled);
    }
  }
}

}
