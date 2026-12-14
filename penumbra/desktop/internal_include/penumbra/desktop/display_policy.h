#ifndef PENUMBRA_DESKTOP_DISPLAY_POLICY_H_
#define PENUMBRA_DESKTOP_DISPLAY_POLICY_H_

#include <span>
#include <string>
#include <vector>

#include "penumbra/interface/port_types.h"
#include "penumbra/reference_player/decoder_blocklist.h"
#include "penumbra/reference_player/feature_blocklist.h"

namespace penumbra::desktop {

class DisplayPolicy {
 public:
  DisplayPolicy(const DeviceProfile& device,
                const std::vector<std::string>& ignored_entries);
  DisplayPolicy(const DeviceProfile& device,
                const std::vector<std::string>& ignored_entries,
                std::span<const FeatureBlocklistEntry> table);

  [[nodiscard]] DisplaySettings Apply(DisplaySettings display) const;
  [[nodiscard]] const FeatureBlocklistEntry* RateMatchBlock() const {
    return rate_match_block_;
  }
  [[nodiscard]] std::string DescribeRateMatchBlock() const;

 private:
  const FeatureBlocklistEntry* rate_match_block_ = nullptr;
};

}

#endif
