#include "penumbra/apple/avplayer_error.h"

#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {
namespace {

constexpr std::string_view kUrlDomain = "NSURLErrorDomain";
constexpr std::string_view kAvFoundationDomain = "AVFoundationErrorDomain";
constexpr std::string_view kCoreMediaDomain = "CoreMediaErrorDomain";

struct Classification {
  absl::StatusCode code = absl::StatusCode::kUnknown;
  PortErrorCategory category = PortErrorCategory::kSource;
};

std::optional<Classification> ClassifyUrlError(int64_t code) {
  switch (code) {
    case -1001:
      return Classification{.code = absl::StatusCode::kDeadlineExceeded,
                            .category = PortErrorCategory::kNetwork};
    case -1008:
    case -1100:
    case -1101:
      return Classification{.code = absl::StatusCode::kNotFound,
                            .category = PortErrorCategory::kNetwork};
    case -1013:
      return Classification{.code = absl::StatusCode::kUnauthenticated,
                            .category = PortErrorCategory::kNetwork};
    case -1102:
    case -1014:
      return Classification{.code = absl::StatusCode::kPermissionDenied,
                            .category = PortErrorCategory::kNetwork};
    case -1002:
    case -1015:
    case -1016:
    case -1017:
      return Classification{.code = absl::StatusCode::kInvalidArgument,
                            .category = PortErrorCategory::kSource};
    default:
      return Classification{.code = absl::StatusCode::kUnavailable,
                            .category = PortErrorCategory::kNetwork};
  }
}

std::optional<Classification> ClassifyAvFoundationError(int64_t code) {
  switch (code) {
    case -11828:
    case -11822:
      return Classification{.code = absl::StatusCode::kUnimplemented,
                            .category = PortErrorCategory::kSource};
    case -11821:
    case -11829:
      return Classification{.code = absl::StatusCode::kDataLoss,
                            .category = PortErrorCategory::kSource};
    case -11835:
    case -11836:
      return Classification{.code = absl::StatusCode::kPermissionDenied,
                            .category = PortErrorCategory::kNetwork};
    case -11800:
      return std::nullopt;
    default:
      return Classification{.code = absl::StatusCode::kInvalidArgument,
                            .category = PortErrorCategory::kSource};
  }
}

std::optional<Classification> ClassifyCoreMediaError(int64_t code) {
  switch (code) {
    case -12938:
      return Classification{.code = absl::StatusCode::kNotFound,
                            .category = PortErrorCategory::kNetwork};
    case -12660:
      return Classification{.code = absl::StatusCode::kPermissionDenied,
                            .category = PortErrorCategory::kNetwork};
    default:
      return Classification{.code = absl::StatusCode::kInvalidArgument,
                            .category = PortErrorCategory::kSource};
  }
}

std::optional<Classification> Classify(const AvPlayerErrorLink& link) {
  if (link.domain == kUrlDomain) {
    return ClassifyUrlError(link.code);
  }
  if (link.domain == kAvFoundationDomain) {
    return ClassifyAvFoundationError(link.code);
  }
  if (link.domain == kCoreMediaDomain) {
    return ClassifyCoreMediaError(link.code);
  }
  return std::nullopt;
}

}

PortError MapAvPlayerError(const AvPlayerErrorInfo& error,
                           bool playback_started) {
  Classification result;
  for (const AvPlayerErrorLink& link : std::views::reverse(error.chain)) {
    if (const auto classified = Classify(link)) {
      result = *classified;
      break;
    }
  }
  std::string message =
      error.description.empty() ? "AVPlayer failed" : error.description;
  if (!error.chain.empty()) {
    absl::StrAppend(&message, " (", error.chain.front().domain, " ",
                    error.chain.front().code, ")");
  }
  const bool recreate =
      playback_started && result.category == PortErrorCategory::kNetwork;
  return PortError{
      .status = absl::Status(result.code, std::move(message)),
      .category = result.category,
      .recovery = recreate ? RecoveryHint::kRecreate : RecoveryHint::kFatal};
}

}
