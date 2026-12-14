#include "penumbra/desktop/display_policy.h"

#include <span>
#include <string>
#include <vector>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/reference_player/decoder_blocklist.h"
#include "penumbra/reference_player/feature_blocklist.h"
#include "penumbra/reference_player/feature_blocklist_table.h"

namespace penumbra::desktop {

DisplayPolicy::DisplayPolicy(const DeviceProfile& device,
                             const std::vector<std::string>& ignored_entries)
    : DisplayPolicy(device, ignored_entries,
                    std::span<const FeatureBlocklistEntry>(kFeatureBlocklist)) {
}

DisplayPolicy::DisplayPolicy(const DeviceProfile& device,
                             const std::vector<std::string>& ignored_entries,
                             std::span<const FeatureBlocklistEntry> table)
    : rate_match_block_(FindFeatureBlocklistEntry(
          table, BlocklistedFeature::kDisplayRefreshRateMatching, device,
          ignored_entries)) {}

DisplaySettings DisplayPolicy::Apply(DisplaySettings display) const {
  if (rate_match_block_ != nullptr) {
    display.rate_match = DisplayRateMatch::kOff;
  }
  return display;
}

std::string DisplayPolicy::DescribeRateMatchBlock() const {
  if (rate_match_block_ == nullptr) {
    return {};
  }
  return absl::StrCat(
      "display refresh-rate matching is disabled for this "
      "device by blocklist entry ",
      rate_match_block_->match.id, ": ", rate_match_block_->match.reason);
}

}
