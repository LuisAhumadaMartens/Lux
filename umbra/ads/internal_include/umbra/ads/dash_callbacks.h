#ifndef UMBRA_ADS_DASH_CALLBACKS_H_
#define UMBRA_ADS_DASH_CALLBACKS_H_

#include <cstddef>
#include <string>
#include <vector>

#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"

namespace umbra::ads {

class DashCallbackTracker {
 public:
  DashCallbackTracker(std::vector<manifest::DashCallbackEvent> callbacks,
                      std::string mpd_url);

  [[nodiscard]] std::vector<std::string> Advance(penumbra::MediaTime position);
  void Seek(penumbra::MediaTime target);

  [[nodiscard]] std::size_t Remaining() const;

 private:
  std::vector<manifest::DashCallbackEvent> callbacks_;
  std::vector<bool> fired_;
  std::string mpd_url_;
};

}

#endif
