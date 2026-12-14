#ifndef UMBRA_DRM_LICENSE_WRAPPING_H_
#define UMBRA_DRM_LICENSE_WRAPPING_H_

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/http_transport.h"

namespace umbra::drm {

inline constexpr std::string_view kChallengeBase64Token = "{challenge_base64}";
inline constexpr std::string_view kChallengeBase64UrlToken =
    "{challenge_base64url}";

[[nodiscard]] std::vector<penumbra::HttpHeader> ParseLicenseHeaders(
    std::span<const std::string> entries);

[[nodiscard]] std::string BuildLicenseBody(std::string_view body_template,
                                           std::span<const uint8_t> challenge);

[[nodiscard]] absl::StatusOr<std::string> ReadJsonString(
    std::string_view json_path, std::span<const uint8_t> body);

[[nodiscard]] bool IsCompleteJson(std::span<const uint8_t> body);

[[nodiscard]] bool IsJsonArrayAt(std::string_view json_path,
                                 std::span<const uint8_t> body);

[[nodiscard]] absl::StatusOr<std::vector<uint8_t>> UnwrapLicenseResponse(
    std::string_view json_path, std::span<const uint8_t> body);

}

#endif
