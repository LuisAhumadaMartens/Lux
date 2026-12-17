#ifndef TEST_PENUMBRA_PROTOCOL_FAKE_DIGEST_HASHER_H_
#define TEST_PENUMBRA_PROTOCOL_FAKE_DIGEST_HASHER_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/protocol/rtsp_auth.h"

namespace penumbra::protocol {

class FakeDigestHasher final : public DigestHasher {
 public:
  explicit FakeDigestHasher(bool can_hash = true) : can_hash_(can_hash) {}

  std::optional<std::vector<std::uint8_t>> Hash(
      DigestHashFunction function,
      std::span<const std::uint8_t> data) override {
    if (!can_hash_) {
      return std::nullopt;
    }
    const std::size_t size = function == DigestHashFunction::kMd5 ? 16 : 32;
    std::uint32_t state = 2166136261U ^ static_cast<std::uint32_t>(size);
    for (const std::uint8_t byte : data) {
      state = (state ^ byte) * 16777619U;
    }
    std::vector<std::uint8_t> bytes(size);
    for (std::size_t i = 0; i < size; ++i) {
      state = (state ^ static_cast<std::uint32_t>(i)) * 16777619U;
      bytes[i] = static_cast<std::uint8_t>(state >> 24);
    }
    return bytes;
  }

  [[nodiscard]] std::string Hex(DigestHashFunction function,
                                std::string_view text) {
    const std::span<const std::uint8_t> data(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string hex;
    for (const std::uint8_t byte :
         Hash(function, data).value_or(std::vector<std::uint8_t>())) {
      hex.push_back(kDigits[byte >> 4]);
      hex.push_back(kDigits[byte & 0xF]);
    }
    return hex;
  }

 private:
  bool can_hash_;
};

}

#endif
