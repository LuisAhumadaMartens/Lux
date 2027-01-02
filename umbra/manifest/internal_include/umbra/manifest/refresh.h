#ifndef UMBRA_MANIFEST_REFRESH_H_
#define UMBRA_MANIFEST_REFRESH_H_

#include <functional>
#include <memory>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "umbra/manifest/presentation.h"

namespace umbra::manifest {

class PresentationRefresher {
 public:
  virtual ~PresentationRefresher() = default;
  PresentationRefresher(const PresentationRefresher&) = delete;
  PresentationRefresher& operator=(const PresentationRefresher&) = delete;

  virtual void Start() = 0;
  virtual void Stop() = 0;

 protected:
  PresentationRefresher() = default;
};

[[nodiscard]] bool HlsDateRangeEndOnNextValid(const HlsDateRange& range);

[[nodiscard]] absl::Status MergeHlsDateRange(
    const HlsDateRange& previous, HlsDateRange& next, bool strict,
    const std::function<void(std::string_view)>& warning_sink = {});

[[nodiscard]] absl::StatusOr<std::shared_ptr<const Presentation>>
RefreshPresentation(
    const std::shared_ptr<const Presentation>& previous, Presentation next,
    const std::function<void(std::string_view)>& warning_sink = {});

[[nodiscard]] std::shared_ptr<const Presentation> JoinHlsMediaPeriods(
    const std::shared_ptr<const Presentation>& presentation);

}

#endif
