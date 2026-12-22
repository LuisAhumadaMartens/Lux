#ifndef UMBRA_THEME_SVG_PATH_H_
#define UMBRA_THEME_SVG_PATH_H_

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

std::optional<double> ReadSvgNumber(std::string_view& input);
absl::Status AppendSvgArc(std::vector<SvgCommand>& commands, size_t limit,
                          SvgPoint start, SvgPoint radii, double rotation,
                          bool large_arc, bool sweep, SvgPoint end);
absl::StatusOr<std::vector<SvgCommand>> ParseSvgPath(
    std::string_view data, size_t remaining, size_t& source_commands_remaining);

}

#endif
