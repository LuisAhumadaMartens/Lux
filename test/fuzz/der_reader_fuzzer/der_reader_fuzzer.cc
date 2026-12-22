#include <cstddef>
#include <cstdint>

#include "fuzz_target.h"
#include "umbra/base/der_reader.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  static_cast<void>(umbra::base::ValidateDer({data, size}));
  return 0;
}
