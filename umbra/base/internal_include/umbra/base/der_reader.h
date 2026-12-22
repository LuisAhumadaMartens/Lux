#ifndef UMBRA_BASE_DER_READER_H_
#define UMBRA_BASE_DER_READER_H_

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>

namespace umbra::base {

struct DerElement {
  std::uint8_t tag;
  std::span<const std::uint8_t> value;
  std::span<const std::uint8_t> encoded;
};

class DerReader {
 public:
  explicit DerReader(std::span<const std::uint8_t> data) : remaining_(data) {}

  [[nodiscard]] bool empty() const { return remaining_.empty(); }
  [[nodiscard]] std::optional<DerElement> Read();
  [[nodiscard]] std::optional<DerElement> Read(std::uint8_t tag);

 private:
  std::span<const std::uint8_t> remaining_;
};

[[nodiscard]] bool IsDerUtf8String(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<std::chrono::sys_seconds> ReadDerTime(
    const DerElement& element);
[[nodiscard]] bool ValidateDer(std::span<const std::uint8_t> input);

}

#endif
