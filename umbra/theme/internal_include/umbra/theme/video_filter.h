#ifndef UMBRA_THEME_VIDEO_FILTER_H_
#define UMBRA_THEME_VIDEO_FILTER_H_

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "penumbra/interface/port_types.h"
#include "umbra/theme/colour.h"

namespace umbra::theme {

struct ResolvedFilterOperation {
  std::string op;
  std::map<std::string, double> parameters;
  std::map<std::string, Rgba> colours;
};

struct ResolvedFilterStack {
  std::string effect;
  std::map<std::string, double> effect_parameters;
  std::vector<ResolvedFilterOperation> operations;
};

struct PortFilterStack {
  penumbra::VideoFilterStack filter;
  std::optional<double> blur_radius_px;
};

[[nodiscard]] PortFilterStack ToVideoFilterStack(
    const ResolvedFilterStack& stack);

}

#endif
