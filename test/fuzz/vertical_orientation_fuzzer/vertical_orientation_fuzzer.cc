#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "fuzz_target.h"
#include "umbra/text/vertical_orientation.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view text(reinterpret_cast<const char*>(data), size);
  std::size_t covered = 0;
  bool previous_upright = false;
  bool first = true;
  for (const umbra::text::OrientedRun& run :
       umbra::text::SegmentVerticalOrientation(text)) {
    if (run.offset != covered || run.length == 0 ||
        (!first && run.upright == previous_upright)) {
      std::abort();
    }
    covered += run.length;
    previous_upright = run.upright;
    first = false;
  }
  if (covered != size) {
    std::abort();
  }
  return 0;
}
