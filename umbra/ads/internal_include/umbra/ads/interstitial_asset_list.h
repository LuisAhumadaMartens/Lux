#ifndef UMBRA_ADS_INTERSTITIAL_ASSET_LIST_H_
#define UMBRA_ADS_INTERSTITIAL_ASSET_LIST_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/store.h"

namespace umbra::ads {

inline constexpr size_t kMaxAssetListBytes = size_t{1} << 20;
inline constexpr size_t kMaxAssetListAssets = 64;
inline constexpr int kMaxAssetListDepth = 16;

struct InterstitialAsset {
  std::string uri;
  penumbra::TimeDelta duration = penumbra::TimeDelta::Zero();

  friend bool operator==(const InterstitialAsset&,
                         const InterstitialAsset&) = default;
};

struct InterstitialSkipControl {
  std::optional<penumbra::TimeDelta> offset;
  std::optional<penumbra::TimeDelta> duration;
  std::optional<std::string> label_id;

  friend bool operator==(const InterstitialSkipControl&,
                         const InterstitialSkipControl&) = default;
};

struct InterstitialAssetList {
  std::vector<InterstitialAsset> assets;
  std::optional<InterstitialSkipControl> skip_control;
  std::vector<std::string> warnings;

  [[nodiscard]] penumbra::TimeDelta TotalDuration() const;

  friend bool operator==(const InterstitialAssetList&,
                         const InterstitialAssetList&) = default;
};

struct InterstitialAssetListOptions {
  penumbra::TimeDelta timeout = penumbra::TimeDelta::FromMilliseconds(5000);
  size_t max_bytes = kMaxAssetListBytes;
  size_t max_assets = kMaxAssetListAssets;
};

[[nodiscard]] InterstitialAssetListOptions InterstitialAssetListOptionsFrom(
    const settings::Store& settings);

[[nodiscard]] absl::StatusOr<InterstitialAssetList> ParseInterstitialAssetList(
    std::string_view json, const InterstitialAssetListOptions& options = {});

struct InterstitialRequestContext {
  std::string interstitial_id;
  std::string primary_id;
  std::optional<penumbra::TimeDelta> start_offset;
};

[[nodiscard]] std::string AddInterstitialQuery(
    std::string_view uri, const InterstitialRequestContext& context);

[[nodiscard]] InterstitialSkipControl ResolveSkipControl(
    const manifest::HlsInterstitial& interstitial,
    const std::optional<InterstitialSkipControl>& asset_list_override);

}

#endif
