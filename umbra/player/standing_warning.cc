#include "umbra/player/standing_warning.h"

#include "umbra/base/error_detail.h"
#include "umbra/pipeline/media_events.h"

namespace umbra::player::internal {

void StandingWarningTracker::Observe(const pipeline::MediaEvent& event) {
  using pipeline::MediaEventType;
  if (event.type == MediaEventType::kLoadStart) {
    loaded_ = true;
    standing_.reset();
  } else if (event.type == MediaEventType::kEmptied ||
             event.type == MediaEventType::kError) {
    loaded_ = false;
    standing_.reset();
  } else if (event.type == MediaEventType::kWarning && loaded_) {
    standing_ = StandingWarning{.detail = event.detail.has_value()
                                              ? *event.detail
                                              : base::ErrorDetail(),
                                .sequence = ++taken_};
  }
}

}
