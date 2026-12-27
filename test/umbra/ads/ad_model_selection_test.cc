#include "umbra/ads/ad_model_selection.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/ads/ad_timeline.h"

namespace umbra::ads {
namespace {

constexpr AdModelCandidate Offer(
    AdModel model, std::optional<AdModelCause> unsupported = std::nullopt) {
  return {.model = model,
          .kind = AdModelCandidateKind::kOffer,
          .unsupported = unsupported};
}

constexpr AdModelCandidate Signal(
    AdModel model, std::optional<AdModelCause> unsupported = std::nullopt) {
  return {.model = model,
          .kind = AdModelCandidateKind::kSignal,
          .unsupported = unsupported};
}

struct SelectionCase {
  std::string_view name;
  std::vector<AdModelCandidate> candidates;
  AdModelSwitches switches;
  AdModelDecision expected;
};

class SelectAdModelTest : public ::testing::TestWithParam<SelectionCase> {};

TEST_P(SelectAdModelTest, DecidesTheModelReasonAndAbandonedCandidates) {
  const SelectionCase& selection = GetParam();
  EXPECT_EQ(SelectAdModel(selection.candidates, selection.switches),
            selection.expected);
}

const AdModelSwitches kAllOn{};
const AdModelSwitches kClientSideOff{.client_side = false,
                                     .server_guided = true};
const AdModelSwitches kServerGuidedOff{.client_side = true,
                                       .server_guided = false};

INSTANTIATE_TEST_SUITE_P(
    Paths, SelectAdModelTest,
    ::testing::Values(
        SelectionCase{.name = "NoCandidateIsTheDefault",
                      .candidates = {},
                      .switches = kAllOn,
                      .expected = {}},
        SelectionCase{.name = "TheFirstSupportedOfferIsOffered",
                      .candidates = {Offer(AdModel::kClientSide),
                                     Offer(AdModel::kStitched)},
                      .switches = kAllOn,
                      .expected = {.model = AdModel::kClientSide,
                                   .reason = AdModelReason::kOffered,
                                   .offer_index = 0,
                                   .abandoned = {}}},
        SelectionCase{.name = "ASignalBeforeTheFirstOfferDoesNotCommit",
                      .candidates = {Signal(AdModel::kStitched),
                                     Offer(AdModel::kClientSide)},
                      .switches = kAllOn,
                      .expected = {.model = AdModel::kClientSide,
                                   .reason = AdModelReason::kOffered,
                                   .offer_index = 0,
                                   .abandoned = {}}},
        SelectionCase{
            .name = "ASignalBetweenOffersDoesNotCountTowardsTheFallbackIndex",
            .candidates = {Offer(AdModel::kClientSide,
                                 AdModelCause::kNoProvider),
                           Signal(AdModel::kStitched), Offer(AdModel::kNone)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kFallback,
                         .offer_index = 1,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kNoProvider}}}},
        SelectionCase{
            .name = "ASupportedSignalCannotRescueUnsupportedOffers",
            .candidates = {Signal(AdModel::kStitched),
                           Offer(AdModel::kClientSide,
                                 AdModelCause::kNoProvider)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kUnsupported,
                         .offer_index = std::nullopt,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kNoProvider}}}},
        SelectionCase{
            .name = "AServerGuidedOfferOffThePathFallsBack",
            .candidates = {Offer(AdModel::kServerGuided,
                                 AdModelCause::kPlaybackPath),
                           Offer(AdModel::kStitched)},
            .switches = kAllOn,
            .expected =
                {.model = AdModel::kStitched,
                 .reason = AdModelReason::kFallback,
                 .offer_index = 1,
                 .abandoned = {{.model = AdModel::kServerGuided,
                                .cause = AdModelCause::kPlaybackPath}}}},
        SelectionCase{
            .name = "AClientSideOfferOnTheWrongOutputFallsBack",
            .candidates = {Offer(AdModel::kClientSide, AdModelCause::kOutput),
                           Offer(AdModel::kStitched)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kStitched,
                         .reason = AdModelReason::kFallback,
                         .offer_index = 1,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kOutput}}}},
        SelectionCase{
            .name = "AClientSideOfferWithoutAProviderIsAbandoned",
            .candidates = {Offer(AdModel::kClientSide,
                                 AdModelCause::kNoProvider)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kUnsupported,
                         .offer_index = std::nullopt,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kNoProvider}}}},
        SelectionCase{
            .name = "AnOfferThatItsSettingSwitchesOffIsDisabled",
            .candidates = {Offer(AdModel::kClientSide),
                           Offer(AdModel::kServerGuided)},
            .switches = kClientSideOff,
            .expected = {.model = AdModel::kServerGuided,
                         .reason = AdModelReason::kFallback,
                         .offer_index = 1,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kDisabled}}}},
        SelectionCase{
            .name = "DisabledWinsOverAnyOtherCause",
            .candidates = {Offer(AdModel::kServerGuided,
                                 AdModelCause::kPlaybackPath)},
            .switches = kServerGuidedOff,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kUnsupported,
                         .offer_index = std::nullopt,
                         .abandoned = {{.model = AdModel::kServerGuided,
                                        .cause = AdModelCause::kDisabled}}}},
        SelectionCase{
            .name = "NoOfferCanBePresented",
            .candidates = {Offer(AdModel::kServerGuided,
                                 AdModelCause::kPlaybackPath),
                           Offer(AdModel::kClientSide, AdModelCause::kOutput)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kUnsupported,
                         .offer_index = std::nullopt,
                         .abandoned = {{.model = AdModel::kServerGuided,
                                        .cause = AdModelCause::kPlaybackPath},
                                       {.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kOutput}}}},
        SelectionCase{
            .name = "ALastOfferOfNoneIsAFallback",
            .candidates = {Offer(AdModel::kClientSide, AdModelCause::kOutput),
                           Offer(AdModel::kNone)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kFallback,
                         .offer_index = 1,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kOutput}}}},
        SelectionCase{.name = "AStitchedOfferIsAlwaysSupported",
                      .candidates = {Offer(AdModel::kStitched,
                                           AdModelCause::kPlaybackPath)},
                      .switches = kAllOn,
                      .expected = {.model = AdModel::kStitched,
                                   .reason = AdModelReason::kOffered,
                                   .offer_index = 0,
                                   .abandoned = {}}},
        SelectionCase{.name = "ASupportedFirstSignalIsSignalled",
                      .candidates = {Signal(AdModel::kServerGuided)},
                      .switches = kAllOn,
                      .expected = {.model = AdModel::kServerGuided,
                                   .reason = AdModelReason::kSignalled,
                                   .offer_index = std::nullopt,
                                   .abandoned = {}}},
        SelectionCase{
            .name = "AnUnsupportedFirstSignalIsNeverReplacedByTheNext",
            .candidates = {Signal(AdModel::kClientSide, AdModelCause::kOutput),
                           Signal(AdModel::kStitched)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kUnsupported,
                         .offer_index = std::nullopt,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kOutput}}}},
        SelectionCase{
            .name = "ASignalThatItsSettingSwitchesOffIsDisabled",
            .candidates = {Signal(AdModel::kClientSide)},
            .switches = kClientSideOff,
            .expected = {.model = AdModel::kNone,
                         .reason = AdModelReason::kUnsupported,
                         .offer_index = std::nullopt,
                         .abandoned = {{.model = AdModel::kClientSide,
                                        .cause = AdModelCause::kDisabled}}}},
        SelectionCase{
            .name = "AStitchedSignalIsAlwaysSupported",
            .candidates = {Signal(AdModel::kStitched, AdModelCause::kOutput)},
            .switches = kAllOn,
            .expected = {.model = AdModel::kStitched,
                         .reason = AdModelReason::kSignalled,
                         .offer_index = std::nullopt,
                         .abandoned = {}}}),
    [](const ::testing::TestParamInfo<SelectionCase>& info) {
      return std::string(info.param.name);
    });

TEST(AdModelsAreDistinctTest, RefusesAListThatRepeatsAModel) {
  constexpr std::array kDistinct = {AdModel::kServerGuided, AdModel::kStitched,
                                    AdModel::kNone};
  constexpr std::array kRepeated = {AdModel::kStitched, AdModel::kClientSide,
                                    AdModel::kStitched};
  EXPECT_TRUE(AdModelsAreDistinct(kDistinct));
  EXPECT_FALSE(AdModelsAreDistinct(kRepeated));
  EXPECT_TRUE(AdModelsAreDistinct({}));
}

TEST(AdModelNamesTest, SpellEveryValueAsTheGlossaryDoes) {
  EXPECT_EQ(AdModelName(AdModel::kNone), "none");
  EXPECT_EQ(AdModelName(AdModel::kClientSide), "client_side");
  EXPECT_EQ(AdModelName(AdModel::kStitched), "stitched");
  EXPECT_EQ(AdModelName(AdModel::kServerGuided), "server_guided");
  EXPECT_EQ(AdModelReasonName(AdModelReason::kDefault), "default");
  EXPECT_EQ(AdModelReasonName(AdModelReason::kOffered), "offered");
  EXPECT_EQ(AdModelReasonName(AdModelReason::kFallback), "fallback");
  EXPECT_EQ(AdModelReasonName(AdModelReason::kSignalled), "signalled");
  EXPECT_EQ(AdModelReasonName(AdModelReason::kUnsupported), "unsupported");
  EXPECT_EQ(AdModelCauseName(AdModelCause::kDisabled), "disabled");
  EXPECT_EQ(AdModelCauseName(AdModelCause::kNoProvider), "no_provider");
  EXPECT_EQ(AdModelCauseName(AdModelCause::kPlaybackPath), "playback_path");
  EXPECT_EQ(AdModelCauseName(AdModelCause::kOutput), "output");
}

}
}
