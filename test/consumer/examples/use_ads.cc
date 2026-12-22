#include <string>

#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_manager.h"

namespace {

class LegacyProvider final : public umbra::ads::AdProvider {
 public:
  umbra::ads::ProviderResult Prepare(
      const umbra::ads::AdBreak& entry) override {
    static_cast<void>(entry);
    return {};
  }

  umbra::ads::ProviderResult Start(const umbra::ads::Ad& ad) override {
    started_id = ad.id;
    return {};
  }

  umbra::ads::ProviderProgress Advance(penumbra::MediaTime now) override {
    static_cast<void>(now);
    return {};
  }

  std::string started_id;
};

}

int main() {
  const auto cue = umbra::ads::ResolveOffset(
      {.kind = umbra::ads::OffsetKind::kPercentage, .value = 50.0},
      penumbra::TimeDelta::FromSeconds(4));
  if (!cue.has_value() || cue->InMicroseconds() != 2'000'000) {
    return 1;
  }
  umbra::ads::AdBreak entry;
  entry.pod.ads.resize(2);
  entry.pod.ads[1].id = "second";
  LegacyProvider provider;
  const auto now = penumbra::MediaTime::Zero();
  const auto [ok, complete, code, message] = provider.Advance(now);
  if (!ok || complete || !code.empty() || !message.empty() ||
      provider.AdvanceMedia(now) || !provider.StartScheduledAd(entry, 1).ok) {
    return 1;
  }
  return provider.started_id == "second" ? 0 : 1;
}
