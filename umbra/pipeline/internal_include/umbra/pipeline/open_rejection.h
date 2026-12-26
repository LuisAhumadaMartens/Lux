#ifndef UMBRA_PIPELINE_OPEN_REJECTION_H_
#define UMBRA_PIPELINE_OPEN_REJECTION_H_

#include <functional>

#include "absl/status/status.h"
#include "umbra/base/error_detail.h"

namespace umbra::pipeline {

using OpenRejectionHandler =
    std::function<bool(const absl::Status&, const base::ErrorDetail&)>;

}

#endif
