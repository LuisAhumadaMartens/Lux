#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_split.h"
#include "absl/time/time.h"
#include "fuzz_target.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/drm/license_wrapping.h"
#include "umbra/fetch/fetch_failure.h"

namespace {

std::span<const std::uint8_t> AsBytes(std::string_view text) {
  return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

void Require(bool condition) {
  if (!condition) {
    std::abort();
  }
}

void CheckHeaders(std::string_view text) {
  const std::vector<std::string> entries = absl::StrSplit(text, '\n');
  const std::vector<penumbra::HttpHeader> headers =
      umbra::drm::ParseLicenseHeaders(entries);
  Require(headers.size() <= entries.size());
  for (const penumbra::HttpHeader& header : headers) {
    Require(!header.name.empty());
    Require(header.name.find_first_of(": \t\r\n") == std::string::npos);
    Require(header.value.find_first_of("\r\n") == std::string::npos);
  }
  const std::optional<absl::Duration> retry_after =
      umbra::fetch::ParseRetryAfter(headers);
  Require(!retry_after.has_value() || *retry_after >= absl::ZeroDuration());
}

void CheckResponse(std::string_view path, std::span<const std::uint8_t> body) {
  const absl::StatusOr<std::vector<std::uint8_t>> raw =
      umbra::drm::UnwrapLicenseResponse("", body);
  Require(raw.ok());
  Require(*raw == std::vector<std::uint8_t>(body.begin(), body.end()));

  static_cast<void>(umbra::drm::IsCompleteJson(body));
  const bool array = umbra::drm::IsJsonArrayAt(path, body);
  const absl::StatusOr<std::string> value =
      umbra::drm::ReadJsonString(path, body);
  Require(!(array && value.ok()));

  const absl::StatusOr<std::vector<std::uint8_t>> license =
      umbra::drm::UnwrapLicenseResponse(path, body);
  if (path.empty()) {
    return;
  }
  if (!license.ok()) {
    Require(!absl::IsNotFound(license.status()));
    return;
  }
  Require(value.ok());
  Require(!license->empty());
  std::string decoded;
  Require(absl::Base64Unescape(*value, &decoded) ||
          absl::WebSafeBase64Unescape(*value, &decoded));
  Require(std::vector<std::uint8_t>(decoded.begin(), decoded.end()) ==
          *license);
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const std::size_t newline = input.find('\n');
  const std::string_view path =
      newline == std::string_view::npos ? input : input.substr(0, newline);
  const std::string_view body = newline == std::string_view::npos
                                    ? std::string_view()
                                    : input.substr(newline + 1);
  CheckResponse(path, AsBytes(body));
  CheckHeaders(body);
  const std::string request = umbra::drm::BuildLicenseBody(path, AsBytes(body));
  if (path.empty()) {
    Require(request == body);
  }
  return 0;
}
