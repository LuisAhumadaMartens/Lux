#include "umbra/ads/dash_callbacks.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/manifest/dash_url_param.h"
#include "umbra/manifest/presentation.h"

namespace umbra::ads {

DashCallbackTracker::DashCallbackTracker(
    std::vector<manifest::DashCallbackEvent> callbacks, std::string mpd_url)
    : callbacks_(std::move(callbacks)), mpd_url_(std::move(mpd_url)) {
  std::ranges::stable_sort(
      callbacks_,
      [](const manifest::DashCallbackEvent& a,
         const manifest::DashCallbackEvent& b) { return a.time < b.time; });
  fired_.assign(callbacks_.size(), false);
}

std::vector<std::string> DashCallbackTracker::Advance(
    penumbra::MediaTime position) {
  std::vector<std::string> due;
  if (!position.is_finite()) {
    return due;
  }
  for (std::size_t i = 0; i < callbacks_.size(); ++i) {
    const manifest::DashCallbackEvent& callback = callbacks_[i];
    if (fired_[i] || !callback.time.is_finite() || callback.time > position) {
      continue;
    }
    fired_[i] = true;
    if (callback.uri.empty()) {
      continue;
    }
    due.push_back(manifest::DashRequestUri(callback.uri, callback.request_param,
                                           "callback", mpd_url_, nullptr));
  }
  return due;
}

void DashCallbackTracker::Seek(penumbra::MediaTime target) {
  if (!target.is_finite()) {
    return;
  }
  for (std::size_t i = 0; i < callbacks_.size(); ++i) {
    fired_[i] = callbacks_[i].time.is_finite() && callbacks_[i].time < target;
  }
}

std::size_t DashCallbackTracker::Remaining() const {
  return static_cast<std::size_t>(std::ranges::count(fired_, false));
}

}
