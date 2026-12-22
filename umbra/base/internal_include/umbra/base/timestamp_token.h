#ifndef UMBRA_BASE_TIMESTAMP_TOKEN_H_
#define UMBRA_BASE_TIMESTAMP_TOKEN_H_

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace umbra::base {

struct TimestampToken {
  std::span<const std::uint8_t> content_info_der;
  std::span<const std::uint8_t> tst_info_der;
  std::span<const std::uint8_t> policy_oid;
  std::span<const std::uint8_t> imprint_algorithm_der;
  std::span<const std::uint8_t> message_imprint;
  std::span<const std::uint8_t> serial_number;
  std::string_view generation_time;
  std::span<const std::uint8_t> certificate_set_contents;
  std::span<const std::uint8_t> signer_identifier_der;
  std::span<const std::uint8_t> signer_digest_algorithm_der;
  std::span<const std::uint8_t> signed_attributes_implicit_der;
  std::span<const std::uint8_t> signed_message_digest;
  std::span<const std::uint8_t> signature_algorithm_der;
  std::span<const std::uint8_t> signature;
};

[[nodiscard]] std::optional<TimestampToken> ReadTimestampToken(
    std::span<const std::uint8_t> input);

}

#endif
