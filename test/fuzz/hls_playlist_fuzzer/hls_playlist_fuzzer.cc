#include <cstddef>
#include <cstdint>
#include <string_view>

#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/protection.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  static_cast<void>(umbra::manifest::ParseHlsPlaylist(input));
  static_cast<void>(umbra::manifest::ParseHlsAttributeList(input));
  const auto media = umbra::manifest::ParseHlsMediaPlaylist(input);
  if (media.ok()) {
    static_cast<void>(
        umbra::manifest::ProtectionFromHlsKeys(media->index->KeyReferences()));
  }
  return 0;
}
