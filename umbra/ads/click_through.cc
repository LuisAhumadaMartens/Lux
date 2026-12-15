#include "umbra/ads/click_through.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/match.h"

namespace umbra::ads {
namespace {

constexpr std::size_t kMaxClickThroughLength = 8192;

bool IsControlOrSpace(char character) {
  const auto byte = static_cast<unsigned char>(character);
  return byte <= 0x20 || byte == 0x7f;
}

}

bool IsOpenableClickThrough(std::string_view url) {
  if (url.empty() || url.size() > kMaxClickThroughLength ||
      std::ranges::any_of(url, IsControlOrSpace) ||
      url.find('\\') != std::string_view::npos) {
    return false;
  }
  std::string_view rest;
  if (absl::StartsWithIgnoreCase(url, "https://")) {
    rest = url.substr(8);
  } else if (absl::StartsWithIgnoreCase(url, "http://")) {
    rest = url.substr(7);
  } else {
    return false;
  }
  const std::string_view authority = rest.substr(0, rest.find_first_of("/?#"));
  if (authority.empty() || authority.find('@') != std::string_view::npos) {
    return false;
  }
  const std::string_view host = authority.substr(0, authority.rfind(':'));
  return !host.empty();
}

std::string SelectClickThrough(const std::vector<std::string>& urls) {
  if (urls.empty() || !IsOpenableClickThrough(urls.back())) {
    return {};
  }
  return urls.back();
}

}
