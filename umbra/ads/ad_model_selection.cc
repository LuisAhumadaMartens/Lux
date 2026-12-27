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

std::optional<AdModelCause> CauseFor(const AdModelCandidate& candidate,
                                     const AdModelSwitches& switches) {
  if (SwitchedOff(candidate.model, switches)) {
    return AdModelCause::kDisabled;
  }
  if (candidate.model == AdModel::kNone ||
      candidate.model == AdModel::kStitched) {
    return std::nullopt;
  }
  return candidate.unsupported;
}

AdModelDecision Unsupported(std::vector<AbandonedAdModel> abandoned) {
  return {.model = AdModel::kNone,
          .reason = AdModelReason::kUnsupported,
          .offer_index = std::nullopt,
          .abandoned = std::move(abandoned)};
}

AdModelDecision SelectSignal(const AdModelCandidate& signal,
                             const AdModelSwitches& switches) {
  if (const auto cause = CauseFor(signal, switches)) {
    return Unsupported({{.model = signal.model, .cause = *cause}});
  }
  return {.model = signal.model,
          .reason = AdModelReason::kSignalled,
          .offer_index = std::nullopt,
          .abandoned = {}};
}

}

AdModelDecision SelectAdModel(std::span<const AdModelCandidate> candidates,
                              const AdModelSwitches& switches) {
  if (candidates.empty()) {
    return {};
  }
  if (candidates.front().kind == AdModelCandidateKind::kSignal) {
    return SelectSignal(candidates.front(), switches);
  }
  std::vector<AbandonedAdModel> abandoned;
  for (std::size_t index = 0; index < candidates.size(); ++index) {
    const AdModelCandidate& offer = candidates[index];
    if (offer.kind != AdModelCandidateKind::kOffer) {
      continue;
    }
    if (const auto cause = CauseFor(offer, switches)) {
      abandoned.push_back({.model = offer.model, .cause = *cause});
      continue;
    }
    return {.model = offer.model,
            .reason = abandoned.empty() && index == 0
                          ? AdModelReason::kOffered
                          : AdModelReason::kFallback,
            .offer_index = index,
            .abandoned = std::move(abandoned)};
  }
  return Unsupported(std::move(abandoned));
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
