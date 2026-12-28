#ifndef UMBRA_PLAYER_INTERNAL_TEXT_CUE_ID_ALLOCATOR_H_
#define UMBRA_PLAYER_INTERNAL_TEXT_CUE_ID_ALLOCATOR_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "umbra/player/text_track.h"

namespace umbra::player::internal {

class TextTrackCueIdAllocator {
 public:
  [[nodiscard]] static bool Add(TextTrack& track, TextCue cue,
                                uint64_t* assigned_id = nullptr);
  [[nodiscard]] static bool Add(TextTrack& track, BitmapCue cue,
                                uint64_t* assigned_id = nullptr);
  [[nodiscard]] static bool AddSubRipSample(TextTrack& track, double start,
                                            double end, std::string_view text);
  [[nodiscard]] static bool AddKeyedSample(TextTrack& track, TextCue cue);
  [[nodiscard]] static bool AddSplitSample(TextTrack& track, TextCue cue,
                                           uint64_t split_key);
  static void End(TextTrack& track, uint64_t id, double time);
  static void BeginBatch(TextTrack& track);
  static void EndBatch(TextTrack& track);
  [[nodiscard]] static bool MatchesCaption(const TextTrack& track, uint64_t id,
                                           const TextCue& cue);

 private:
  [[nodiscard]] static std::optional<uint64_t> AllocateCueId(TextTrack& track);
  [[nodiscard]] static bool AddWithOrigin(
      TextTrack& track, TextCue cue, uint64_t* assigned_id,
      bool is_subrip_sample, std::optional<uint64_t> sample_key = std::nullopt,
      std::optional<uint64_t> split_key = std::nullopt);
};

}

#endif
