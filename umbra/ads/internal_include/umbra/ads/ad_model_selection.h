#ifndef UMBRA_ADS_AD_MODEL_SELECTION_H_
#define UMBRA_ADS_AD_MODEL_SELECTION_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "umbra/ads/ad_timeline.h"

namespace umbra::ads {

enum class AdModelCandidateKind : std::uint8_t {
  kOffer,
  kSignal,
};

enum class AdModelReason : std::uint8_t {
  kDefault,
  kOffered,
  kFallback,
  kSignalled,
  kUnsupported,
};

enum class AdModelCause : std::uint8_t {
  kDisabled,
  kNoProvider,
  kPlaybackPath,
  kOutput,
};

struct AdModelCandidate {
  AdModel model = AdModel::kNone;
  AdModelCandidateKind kind = AdModelCandidateKind::kOffer;
  std::optional<AdModelCause> unsupported;

  friend bool operator==(const AdModelCandidate&,
                         const AdModelCandidate&) = default;
};

struct AdModelSwitches {
  bool client_side = true;
  bool server_guided = true;

  friend bool operator==(const AdModelSwitches&,
                         const AdModelSwitches&) = default;
};

struct AbandonedAdModel {
  AdModel model = AdModel::kNone;
  AdModelCause cause = AdModelCause::kDisabled;

  friend bool operator==(const AbandonedAdModel&,
                         const AbandonedAdModel&) = default;
};

struct AdModelDecision {
  AdModel model = AdModel::kNone;
  AdModelReason reason = AdModelReason::kDefault;
  std::optional<std::size_t> offer_index;
  std::vector<AbandonedAdModel> abandoned;

  friend bool operator==(const AdModelDecision&,
                         const AdModelDecision&) = default;
};

[[nodiscard]] AdModelDecision SelectAdSignal(
    AdModel model, std::optional<AdModelCause> unsupported,
    const AdModelSwitches& switches);

[[nodiscard]] AdModelDecision SelectAdModel(
    std::span<const AdModelCandidate> candidates,
    const AdModelSwitches& switches);

[[nodiscard]] bool AdModelsAreDistinct(std::span<const AdModel> models);

[[nodiscard]] std::string_view AdModelName(AdModel model);
[[nodiscard]] std::string_view AdModelReasonName(AdModelReason reason);
[[nodiscard]] std::string_view AdModelCauseName(AdModelCause cause);

}

#endif
