#ifndef UMBRA_PIPELINE_URL_PLAYER_EMULATION_H_
#define UMBRA_PIPELINE_URL_PLAYER_EMULATION_H_

#include <optional>
#include <string_view>

#include "penumbra/interface/url_player_types.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/url_player_emulation_table.h"

namespace umbra::pipeline {

[[nodiscard]] bool UrlPlayerHasFeature(
    const penumbra::UrlPlayerFeatures& features, UrlPlayerFeature feature);
[[nodiscard]] const UrlPlayerGapRow& UrlPlayerGapInfo(UrlPlayerGap gap);
[[nodiscard]] base::ErrorDetail UrlPlayerGapDetail(UrlPlayerGap gap);
[[nodiscard]] std::optional<base::ErrorDetail> CheckUrlPlayerGap(
    UrlPlayerGap gap, const penumbra::UrlPlayerCapabilities& capabilities);
[[nodiscard]] std::optional<base::ErrorDetail> CheckUrlPlayerRate(
    double rate, const penumbra::UrlPlayerCapabilities& capabilities);
[[nodiscard]] bool UrlPlayerHonoursSetting(std::string_view key);
[[nodiscard]] std::optional<base::ErrorDetail> CheckUrlPlayerSetting(
    std::string_view key);

}

#endif
