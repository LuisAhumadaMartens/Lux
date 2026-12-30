#ifndef UMBRA_PLAYER_AD_SEEK_POLICY_H_
#define UMBRA_PLAYER_AD_SEEK_POLICY_H_

#include "umbra/settings/settings_keys.h"

namespace umbra::player::internal {

inline bool PlayCrossedBreak(settings::AdsSeekPlaySkippedBreaks policy,
                             bool inside_break, bool last, bool restrict_jump) {
  return restrict_jump ||
         (!inside_break &&
          (policy == settings::AdsSeekPlaySkippedBreaks::kAll ||
           (last && policy == settings::AdsSeekPlaySkippedBreaks::kLast)));
}

}

#endif
