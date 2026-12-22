#ifndef UMBRA_THEME_SVG_SHAPE_H_
#define UMBRA_THEME_SVG_SHAPE_H_

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

std::optional<double> ParseSvgNumber(std::string_view input);
std::optional<std::vector<double>> ParseSvgNumberList(std::string_view input,
                                                      size_t max_values);
absl::StatusOr<std::vector<SvgCommand>> NormaliseSvgShape(
    std::string_view element, const SvgAttributes& attributes, size_t remaining,
    size_t& source_commands_remaining);

}

#endif
