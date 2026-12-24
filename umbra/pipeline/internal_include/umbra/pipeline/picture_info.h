#ifndef UMBRA_PIPELINE_PICTURE_INFO_H_
#define UMBRA_PIPELINE_PICTURE_INFO_H_

#include <cstdint>

namespace umbra::pipeline {

struct PictureInfo {
  std::int32_t display_width = 0;
  std::int32_t display_height = 0;
  std::uint64_t period = 0;

  friend bool operator==(const PictureInfo&, const PictureInfo&) = default;
};

}

#endif
