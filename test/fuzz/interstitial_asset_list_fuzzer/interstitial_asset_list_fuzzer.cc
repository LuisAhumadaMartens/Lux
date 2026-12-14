#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "umbra/ads/interstitial_asset_list.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  umbra::ads::InterstitialAssetListOptions options;
  options.max_bytes = 4096;
  options.max_assets = 8;
  const auto parsed = umbra::ads::ParseInterstitialAssetList(input, options);
  if (!parsed.ok()) {
    return 0;
  }
  umbra::ads::InterstitialRequestContext context;
  context.interstitial_id = std::string(input.substr(0, 16));
  context.start_offset = parsed->TotalDuration();
  for (const umbra::ads::InterstitialAsset& asset : parsed->assets) {
    static_cast<void>(umbra::ads::AddInterstitialQuery(asset.uri, context));
  }
  return 0;
}
