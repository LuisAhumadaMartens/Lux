#ifndef UMBRA_PLAYER_URL_TEXT_TRACKS_H_
#define UMBRA_PLAYER_URL_TEXT_TRACKS_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/url_player_types.h"
#include "umbra/player/text_track.h"

namespace umbra::player::internal {

class UrlTextTracks {
 public:
  using Select = std::function<bool(std::string_view id)>;

  UrlTextTracks(TextTrackList& tracks, Select select);
  UrlTextTracks(const UrlTextTracks&) = delete;
  UrlTextTracks& operator=(const UrlTextTracks&) = delete;
  ~UrlTextTracks();

  void Sync(const std::vector<penumbra::UrlTrack>& reported,
            size_t cue_budget_bytes);
  void Clear();

 private:
  struct Entry {
    std::string id;
    std::string label;
    std::string language;
    bool descriptive = false;
    bool platform_selected = false;
    TextTrackMode mode = TextTrackMode::kDisabled;
    std::shared_ptr<TextTrack> track;
  };

  [[nodiscard]] static bool Describes(const Entry& entry,
                                      const penumbra::UrlTrack& track);
  [[nodiscard]] bool Rendered(const Entry& entry) const;
  [[nodiscard]] Entry* Find(const TextTrack* track);
  [[nodiscard]] std::vector<std::shared_ptr<TextTrack>> Listed() const;
  static void Apply(Entry& entry, TextTrackMode mode);
  void FollowPlatform(const std::vector<penumbra::UrlTrack>& reported);
  void OnModeChanged(const TextTrack* track);

  TextTrackList* tracks_;
  Select select_;
  std::vector<Entry> entries_;
  std::string chosen_;
  bool viewer_chose_ = false;
  uint64_t revision_ = 0;
  uint64_t clears_ = 0;
};

}

#endif
