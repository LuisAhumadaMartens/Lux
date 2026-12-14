#include <cstddef>
#include <cstdint>
#include <string_view>

#include "umbra/manifest/dash_mpd_parser.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  static_cast<void>(umbra::manifest::ParseDashMpd(input));
  static_cast<void>(
      umbra::manifest::ParseDashListMpd(input, "https://ads.test/list.mpd"));
  return 0;
}
