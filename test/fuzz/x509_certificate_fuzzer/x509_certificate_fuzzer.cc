#include <cstddef>
#include <cstdint>

#include "fuzz_target.h"
#include "umbra/base/x509_certificate.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  static_cast<void>(umbra::base::ReadX509Certificate({data, size}));
  return 0;
}
