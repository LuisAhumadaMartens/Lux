#ifndef UMBRA_ADS_CLICK_THROUGH_H_
#define UMBRA_ADS_CLICK_THROUGH_H_

#include <string>
#include <string_view>
#include <vector>

namespace umbra::ads {

[[nodiscard]] bool IsOpenableClickThrough(std::string_view url);

[[nodiscard]] std::string SelectClickThrough(
    const std::vector<std::string>& urls);

}

#endif
