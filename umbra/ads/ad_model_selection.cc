#include "umbra/ads/ad_model_selection.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/ads/ad_timeline.h"

namespace umbra::ads {
namespace {

bool SwitchedOff(AdModel model, const AdModelSwitches& switches) {
  switch (model) {
    case AdModel::kClientSide:
      return !switches.client_side;
    case AdModel::kServerGuided:
      return !switches.server_guided;
    case AdModel::kNone:
    case AdModel::kStitched:
      return false;
  }
  return false;
}

std::optional<AdModelCause> CauseFor(AdModel model,
                                     std::optional<AdModelCause> unsupported,
                                     const AdModelSwitches& switches) {
  if (SwitchedOff(model, switches)) {
    return AdModelCause::kDisabled;
  }
  if (model == AdModel::kNone || model == AdModel::kStitched) {
    return std::nullopt;
  }
  return unsupported;
}

AdModelDecision Unsupported(std::vector<AbandonedAdModel> abandoned) {
  return {.model = AdModel::kNone,
          .reason = AdModelReason::kUnsupported,
          .offer_index = std::nullopt,
          .abandoned = std::move(abandoned)};
}

}

AdModelDecision SelectAdSignal(AdModel model,
                               std::optional<AdModelCause> unsupported,
                               const AdModelSwitches& switches) {
  if (const auto cause = CauseFor(model, unsupported, switches)) {
    return Unsupported({{.model = model, .cause = *cause}});
  }
  return {.model = model,
          .reason = AdModelReason::kSignalled,
          .offer_index = std::nullopt,
          .abandoned = {}};
}

AdModelDecision SelectAdModel(std::span<const AdModelCandidate> candidates,
                              const AdModelSwitches& switches) {
  std::vector<AbandonedAdModel> abandoned;
  for (const AdModelCandidate& offer : candidates) {
    if (offer.kind != AdModelCandidateKind::kOffer) {
      continue;
    }
    if (const auto cause = CauseFor(offer.model, offer.unsupported, switches)) {
      abandoned.push_back({.model = offer.model, .cause = *cause});
      continue;
    }
    return {.model = offer.model,
            .reason = abandoned.empty() ? AdModelReason::kOffered
                                        : AdModelReason::kFallback,
            .offer_index = abandoned.size(),
            .abandoned = std::move(abandoned)};
  }
  if (!abandoned.empty()) {
    return Unsupported(std::move(abandoned));
  }
  if (candidates.empty()) {
    return {};
  }
  const AdModelCandidate& signal = candidates.front();
  return SelectAdSignal(signal.model, signal.unsupported, switches);
}

bool AdModelsAreDistinct(std::span<const AdModel> models) {
  for (std::size_t index = 0; index < models.size(); ++index) {
    for (std::size_t later = index + 1; later < models.size(); ++later) {
      if (models[index] == models[later]) {
        return false;
      }
    }
  }
  return true;
}

std::string_view AdModelName(AdModel model) {
  switch (model) {
    case AdModel::kNone:
      return "none";
    case AdModel::kClientSide:
      return "client_side";
    case AdModel::kStitched:
      return "stitched";
    case AdModel::kServerGuided:
      return "server_guided";
  }
  return "none";
}

std::string_view AdModelReasonName(AdModelReason reason) {
  switch (reason) {
    case AdModelReason::kDefault:
      return "default";
    case AdModelReason::kOffered:
      return "offered";
    case AdModelReason::kFallback:
      return "fallback";
    case AdModelReason::kSignalled:
      return "signalled";
    case AdModelReason::kUnsupported:
      return "unsupported";
  }
  return "default";
}

std::string_view AdModelCauseName(AdModelCause cause) {
  switch (cause) {
    case AdModelCause::kDisabled:
      return "disabled";
    case AdModelCause::kNoProvider:
      return "no_provider";
    case AdModelCause::kPlaybackPath:
      return "playback_path";
    case AdModelCause::kOutput:
      return "output";
  }
  return "disabled";
}

}
