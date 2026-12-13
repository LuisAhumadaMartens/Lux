#include <cstddef>
#include <exception>
#include <iostream>

#include "umbra/player/text_track.h"

int main() try {
  constexpr std::size_t kTrackBudget = 4096;
  umbra::player::TextTrack track(umbra::player::TextTrackKind::kCaptions,
                                 "Captions", "en", kTrackBudget);
  umbra::player::TextCue cue;
  cue.id = 1;
  cue.end_time = 1.0;
  if (!track.AddCue(cue)) {
    return 1;
  }

  cue.id = 2;
  cue.start_time = 1.0;
  cue.end_time = 2.0;
  cue.size = 75.0;
  cue.snap_to_lines = false;
  cue.constrain_size_to_anchor = true;
  if (!track.AddCue(cue)) {
    return 1;
  }

  const auto cues = track.cues();
  if (cues.size() != 2 || cues[0].id != 1 || cues[0].constrain_size_to_anchor ||
      cues[1].id != 2 || !cues[1].constrain_size_to_anchor ||
      cues[1].size != cue.size) {
    return 1;
  }
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
