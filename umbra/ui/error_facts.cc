#include "umbra/ui/error_facts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"

namespace umbra::ui {
namespace {

constexpr int kMaxCauses = 8;
constexpr std::size_t kMaxHostLength = 255;
constexpr std::size_t kMaxCodecLength = 64;
constexpr std::int32_t kMaxAttempts = 1000;

struct Scheme {
  std::string_view prefix;
  std::string_view default_port;
};

constexpr Scheme kHttps{.prefix = "https://", .default_port = ":443"};
constexpr Scheme kHttp{.prefix = "http://", .default_port = ":80"};

std::string_view Recorded(const base::ErrorDetail& detail,
                          const std::string& key) {
  const base::ErrorDetail* current = &detail;
  for (int depth = 0; current != nullptr && depth < kMaxCauses; ++depth) {
    const auto found = current->context.find(key);
    if (found != current->context.end() && !found->second.empty()) {
      return found->second;
    }
    current = current->cause.get();
  }
  return {};
}

std::int32_t Number(std::string_view text, std::int32_t minimum,
                    std::int32_t maximum) {
  std::int32_t value = 0;
  if (!absl::SimpleAtoi(text, &value) || value < minimum || value > maximum) {
    return 0;
  }
  return value;
}

bool HostCharacter(char c) {
  return absl::ascii_isalnum(static_cast<unsigned char>(c)) || c == '.' ||
         c == '-' || c == '_' || c == ':' || c == '[' || c == ']';
}

std::string ServerOf(std::string_view url) {
  const Scheme* scheme = nullptr;
  if (url.starts_with(kHttps.prefix)) {
    scheme = &kHttps;
  } else if (url.starts_with(kHttp.prefix)) {
    scheme = &kHttp;
  } else {
    return {};
  }
  url.remove_prefix(scheme->prefix.size());
  std::string_view host = url.substr(0, url.find_first_of("/?#\\ "));
  if (const std::size_t at = host.rfind('@'); at != std::string_view::npos) {
    host.remove_prefix(at + 1);
  }
  if (host.ends_with(scheme->default_port)) {
    host.remove_suffix(scheme->default_port.size());
  }
  if (host.empty() || host.size() > kMaxHostLength ||
      !std::ranges::all_of(host, HostCharacter)) {
    return {};
  }
  return std::string(host);
}

bool CodecCharacter(char c) {
  return absl::ascii_isalnum(static_cast<unsigned char>(c)) || c == '.' ||
         c == '-' || c == '+' || c == ',' || c == ' ';
}

std::string CodecOf(std::string_view codec) {
  if (codec.size() > kMaxCodecLength ||
      !std::ranges::all_of(codec, CodecCharacter)) {
    return {};
  }
  return std::string(codec);
}

}

ErrorFacts ErrorFactsOf(const base::ErrorDetail& detail) {
  ErrorFacts facts;
  facts.server_reply = Number(Recorded(detail, "http_status"), 100, 599);
  facts.server = ServerOf(Recorded(detail, "url"));
  facts.attempts = Number(Recorded(detail, "attempts"), 1, kMaxAttempts);
  if (facts.attempts != 0) {
    facts.attempt_limit =
        Number(Recorded(detail, "attempt_limit"), facts.attempts, kMaxAttempts);
  }
  facts.codec = CodecOf(Recorded(detail, "codec"));
  return facts;
}

std::vector<ErrorRow> ErrorRowsOf(base::ErrorCode code,
                                  const ErrorFacts& facts) {
  std::vector<ErrorRow> rows;
  if (facts.empty()) {
    return rows;
  }
  const auto add = [&rows](std::string_view label_key, std::string value,
                           std::int32_t limit) {
    if (!value.empty()) {
      rows.push_back({.label_key = std::string(label_key),
                      .value = std::move(value),
                      .limit = limit});
    }
  };
  if (const base::ErrorCatalogueEntry* entry = base::FindError(code)) {
    add("error.detail.name", std::string(entry->name), 0);
    add("error.detail.reason", std::string(entry->description), 0);
  }
  add("error.detail.server_reply",
      facts.server_reply == 0 ? std::string()
                              : absl::StrCat(facts.server_reply),
      0);
  add("error.detail.server", facts.server, 0);
  add("error.detail.attempts",
      facts.attempts == 0 ? std::string() : absl::StrCat(facts.attempts),
      facts.attempt_limit);
  add("error.detail.codec", facts.codec, 0);
  return rows;
}

}
