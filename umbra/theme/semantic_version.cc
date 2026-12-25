#include "umbra/theme/semantic_version.h"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <string_view>

namespace umbra::theme {
namespace {

std::string_view TakeIdentifier(std::string_view& list) {
  const std::size_t dot = list.find('.');
  const std::string_view identifier = list.substr(0, dot);
  list.remove_prefix(dot == std::string_view::npos ? list.size() : dot + 1);
  return identifier;
}

bool IsNumber(std::string_view identifier) {
  return std::ranges::all_of(
      identifier, [](char value) { return value >= '0' && value <= '9'; });
}

std::strong_ordering CompareIdentifiers(std::string_view left,
                                        std::string_view right) {
  const bool left_is_number = IsNumber(left);
  if (left_is_number != IsNumber(right)) {
    return left_is_number ? std::strong_ordering::less
                          : std::strong_ordering::greater;
  }
  if (left_is_number && left.size() != right.size()) {
    return left.size() <=> right.size();
  }
  return left.compare(right) <=> 0;
}

std::strong_ordering CompareLists(std::string_view left,
                                  std::string_view right) {
  while (!left.empty() && !right.empty()) {
    const std::strong_ordering order =
        CompareIdentifiers(TakeIdentifier(left), TakeIdentifier(right));
    if (order != 0) {
      return order;
    }
  }
  return left.size() <=> right.size();
}

}

std::strong_ordering CompareSemanticVersions(std::string_view left,
                                             std::string_view right) {
  const std::size_t left_dash = left.find('-');
  const std::size_t right_dash = right.find('-');
  const std::strong_ordering core =
      CompareLists(left.substr(0, left_dash), right.substr(0, right_dash));
  if (core != 0) {
    return core;
  }
  const bool left_is_release = left_dash == std::string_view::npos;
  const bool right_is_release = right_dash == std::string_view::npos;
  if (left_is_release || right_is_release) {
    return static_cast<int>(left_is_release) <=>
           static_cast<int>(right_is_release);
  }
  return CompareLists(left.substr(left_dash + 1), right.substr(right_dash + 1));
}

}
