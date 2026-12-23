#ifndef UMBRA_THEME_SVG_ICON_H_
#define UMBRA_THEME_SVG_ICON_H_

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace umbra::theme {

inline constexpr size_t kMaxSvgCommands = 4096;

enum class SvgOp { kMove, kLine, kCubic, kClose };

struct SvgPoint {
  double x;
  double y;
};

struct SvgCommand {
  SvgOp op;
  SvgPoint end;
  SvgPoint control1;
  SvgPoint control2;
};

using SvgAttributes = std::map<std::string, std::string, std::less<>>;

struct SvgNode {
  std::string element;
  SvgAttributes attributes;
  std::optional<size_t> parent;
  std::vector<SvgCommand> commands;
};

struct SvgIcon {
  std::array<double, 4> view_box;
  std::vector<SvgNode> nodes;
};

[[nodiscard]] absl::StatusOr<SvgIcon> ReadSvgIcon(std::string_view source);

[[nodiscard]] absl::StatusOr<std::string> WriteSvgIcon(const SvgIcon& icon);

}

#endif
