#ifndef UMBRA_PLAYER_AD_BREAKS_H_
#define UMBRA_PLAYER_AD_BREAKS_H_

#include <optional>
#include <string>

namespace umbra::player {

struct StitchedAdBreak {
  std::string id;
  double start = 0.0;
  double duration = 0.0;
};

struct InterstitialAdBreak {
  std::string id;
  double content_start = 0.0;
  double duration = 0.0;
  std::optional<double> resume_offset;
};

struct ClientSideAdBreak {
  std::string id;
  double content_start = 0.0;
};

struct AdBreakInfo {
  std::string id;
  double start = 0.0;
  double end = 0.0;
  double content_start = 0.0;
  double content_resume = 0.0;

  friend bool operator==(const AdBreakInfo&, const AdBreakInfo&) = default;
};

class AdTimeMapping {
 public:
  virtual ~AdTimeMapping() = default;
  [[nodiscard]] virtual bool HasMapping() const = 0;
  [[nodiscard]] virtual double ContentTimeForStreamTime(
      double stream_time) const = 0;
  [[nodiscard]] virtual double StreamTimeForContentTime(
      double content_time) const = 0;
  [[nodiscard]] virtual std::optional<AdBreakInfo> PreviousBreakForStreamTime(
      double stream_time) const = 0;
};

}

#endif
