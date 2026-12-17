#include "penumbra/protocol/rtsp_auth.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/protocol/sdp.h"

namespace penumbra::protocol {
namespace {

struct AuthParameter {
  std::string name;
  std::string value;
};

std::size_t SkipSeparators(std::string_view text, std::size_t position) {
  while (position < text.size() &&
         (text[position] == ' ' || text[position] == ',' ||
          text[position] == '\t')) {
    ++position;
  }
  return position;
}

std::size_t ReadQuoted(std::string_view text, std::size_t position,
                       std::string& value) {
  ++position;
  while (position < text.size() && text[position] != '"') {
    if (text[position] == '\\' && position + 1 < text.size()) {
      ++position;
    }
    value.push_back(text[position]);
    ++position;
  }
  return position + 1;
}

std::size_t ReadToken(std::string_view text, std::size_t position,
                      std::string& value) {
  const std::size_t end = text.find(',', position);
  const std::size_t stop = end == std::string_view::npos ? text.size() : end;
  value = std::string(TrimAscii(text.substr(position, stop - position)));
  return stop;
}

std::vector<AuthParameter> ParseAuthParameters(std::string_view text) {
  std::vector<AuthParameter> parameters;
  std::size_t position = 0;
  while (position < text.size()) {
    position = SkipSeparators(text, position);
    const std::size_t equals = text.find('=', position);
    if (equals == std::string_view::npos) {
      break;
    }
    AuthParameter parameter;
    parameter.name =
        LowerAscii(TrimAscii(text.substr(position, equals - position)));
    position = equals + 1;
    while (position < text.size() && text[position] == ' ') {
      ++position;
    }
    if (position < text.size() && text[position] == '"') {
      position = ReadQuoted(text, position, parameter.value);
    } else {
      position = ReadToken(text, position, parameter.value);
    }
    parameters.push_back(std::move(parameter));
  }
  return parameters;
}

std::optional<DigestAlgorithm> ParseAlgorithm(std::string_view text) {
  const std::string lowered = LowerAscii(text);
  if (lowered == "md5") {
    return DigestAlgorithm::kMd5;
  }
  if (lowered == "md5-sess") {
    return DigestAlgorithm::kMd5Session;
  }
  if (lowered == "sha-256") {
    return DigestAlgorithm::kSha256;
  }
  if (lowered == "sha-256-sess") {
    return DigestAlgorithm::kSha256Session;
  }
  return std::nullopt;
}

bool QopOffersAuth(std::string_view value) {
  std::size_t position = 0;
  while (position <= value.size()) {
    std::size_t end = value.find(',', position);
    if (end == std::string_view::npos) {
      end = value.size();
    }
    if (EqualsIgnoreAsciiCase(TrimAscii(value.substr(position, end - position)),
                              "auth")) {
      return true;
    }
    position = end + 1;
  }
  return false;
}

std::optional<RtspAuthChallenge> ParseOneChallenge(std::string_view value) {
  value = TrimAscii(value);
  const std::size_t space = value.find(' ');
  const std::string_view scheme = value.substr(0, space);
  const std::string_view rest = space == std::string_view::npos
                                    ? std::string_view()
                                    : value.substr(space + 1);
  RtspAuthChallenge challenge;
  if (EqualsIgnoreAsciiCase(scheme, "basic")) {
    challenge.scheme = RtspAuthScheme::kBasic;
    for (const AuthParameter& parameter : ParseAuthParameters(rest)) {
      if (parameter.name == "realm") {
        challenge.realm = parameter.value;
      }
    }
    return challenge;
  }
  if (!EqualsIgnoreAsciiCase(scheme, "digest")) {
    return std::nullopt;
  }
  challenge.scheme = RtspAuthScheme::kDigest;
  bool has_nonce = false;
  for (const AuthParameter& parameter : ParseAuthParameters(rest)) {
    if (parameter.name == "realm") {
      challenge.realm = parameter.value;
    } else if (parameter.name == "nonce") {
      challenge.nonce = parameter.value;
      has_nonce = true;
    } else if (parameter.name == "opaque") {
      challenge.opaque = parameter.value;
    } else if (parameter.name == "stale") {
      challenge.stale = EqualsIgnoreAsciiCase(parameter.value, "true");
    } else if (parameter.name == "qop") {
      challenge.qop_auth = QopOffersAuth(parameter.value);
    } else if (parameter.name == "algorithm") {
      const std::optional<DigestAlgorithm> algorithm =
          ParseAlgorithm(parameter.value);
      if (!algorithm.has_value()) {
        return std::nullopt;
      }
      challenge.algorithm = *algorithm;
    }
  }
  if (!has_nonce) {
    return std::nullopt;
  }
  return challenge;
}

bool IsSha256(DigestAlgorithm algorithm) {
  return algorithm == DigestAlgorithm::kSha256 ||
         algorithm == DigestAlgorithm::kSha256Session;
}

bool IsSession(DigestAlgorithm algorithm) {
  return algorithm == DigestAlgorithm::kMd5Session ||
         algorithm == DigestAlgorithm::kSha256Session;
}

std::string_view AlgorithmName(DigestAlgorithm algorithm) {
  switch (algorithm) {
    case DigestAlgorithm::kMd5:
      return "MD5";
    case DigestAlgorithm::kMd5Session:
      return "MD5-sess";
    case DigestAlgorithm::kSha256:
      return "SHA-256";
    case DigestAlgorithm::kSha256Session:
      return "SHA-256-sess";
  }
  return "MD5";
}

std::optional<std::string> HashHex(DigestHasher* hasher,
                                   DigestAlgorithm algorithm,
                                   std::string_view data) {
  if (hasher == nullptr) {
    return std::nullopt;
  }
  const std::span<const uint8_t> bytes(
      reinterpret_cast<const uint8_t*>(data.data()), data.size());
  const std::optional<std::vector<uint8_t>> digest =
      hasher->Hash(IsSha256(algorithm) ? DigestHashFunction::kSha256
                                       : DigestHashFunction::kMd5,
                   bytes);
  if (!digest.has_value()) {
    return std::nullopt;
  }
  constexpr std::string_view kHexDigits = "0123456789abcdef";
  std::string hex;
  hex.reserve(digest->size() * 2);
  for (const uint8_t byte : *digest) {
    hex.push_back(kHexDigits[byte >> 4]);
    hex.push_back(kHexDigits[byte & 0xF]);
  }
  return hex;
}

std::string Quote(std::string_view value) {
  std::string quoted = "\"";
  for (const char c : value) {
    if (c == '"' || c == '\\') {
      quoted.push_back('\\');
    }
    quoted.push_back(c);
  }
  quoted.push_back('"');
  return quoted;
}

}

std::string EncodeBase64(std::string_view data) {
  constexpr std::string_view kAlphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  std::size_t i = 0;
  while (i + 2 < data.size()) {
    const uint32_t block = (static_cast<uint8_t>(data[i]) << 16) |
                           (static_cast<uint8_t>(data[i + 1]) << 8) |
                           static_cast<uint8_t>(data[i + 2]);
    out.push_back(kAlphabet[(block >> 18) & 63]);
    out.push_back(kAlphabet[(block >> 12) & 63]);
    out.push_back(kAlphabet[(block >> 6) & 63]);
    out.push_back(kAlphabet[block & 63]);
    i += 3;
  }
  if (i + 1 == data.size()) {
    const uint32_t block = static_cast<uint8_t>(data[i]) << 16;
    out.push_back(kAlphabet[(block >> 18) & 63]);
    out.push_back(kAlphabet[(block >> 12) & 63]);
    out.append("==");
  } else if (i + 2 == data.size()) {
    const uint32_t block = (static_cast<uint8_t>(data[i]) << 16) |
                           (static_cast<uint8_t>(data[i + 1]) << 8);
    out.push_back(kAlphabet[(block >> 18) & 63]);
    out.push_back(kAlphabet[(block >> 12) & 63]);
    out.push_back(kAlphabet[(block >> 6) & 63]);
    out.push_back('=');
  }
  return out;
}

std::optional<RtspAuthChallenge> ChooseAuthChallenge(
    const std::vector<std::string_view>& header_values) {
  std::optional<RtspAuthChallenge> best;
  for (const std::string_view value : header_values) {
    std::optional<RtspAuthChallenge> challenge = ParseOneChallenge(value);
    if (!challenge.has_value()) {
      continue;
    }
    const bool better =
        !best.has_value() ||
        (challenge->scheme == RtspAuthScheme::kDigest &&
         (best->scheme == RtspAuthScheme::kBasic ||
          (IsSha256(challenge->algorithm) && !IsSha256(best->algorithm))));
    if (better) {
      best = std::move(challenge);
    }
  }
  return best;
}

RtspAuthenticator::RtspAuthenticator(RtspAuthChallenge challenge,
                                     RtspCredentials credentials,
                                     std::string client_nonce,
                                     std::shared_ptr<DigestHasher> hasher)
    : challenge_(std::move(challenge)),
      credentials_(std::move(credentials)),
      client_nonce_(std::move(client_nonce)),
      hasher_(std::move(hasher)) {}

bool RtspAuthenticator::CanAuthorize() const {
  return challenge_.scheme == RtspAuthScheme::kBasic ||
         HashHex(hasher_.get(), challenge_.algorithm, "").has_value();
}

std::optional<std::string> RtspAuthenticator::Authorize(std::string_view method,
                                                        std::string_view uri) {
  if (challenge_.scheme == RtspAuthScheme::kBasic) {
    return "Basic " + EncodeBase64(credentials_.Username() + ":" +
                                   credentials_.Password());
  }
  const auto hash = [this](std::string_view data) {
    return HashHex(hasher_.get(), challenge_.algorithm, data);
  };
  std::optional<std::string> ha1 =
      hash(credentials_.Username() + ":" + challenge_.realm + ":" +
           credentials_.Password());
  if (ha1.has_value() && IsSession(challenge_.algorithm)) {
    ha1 = hash(*ha1 + ":" + challenge_.nonce + ":" + client_nonce_);
  }
  const std::optional<std::string> ha2 =
      hash(std::string(method) + ":" + std::string(uri));
  if (!ha1.has_value() || !ha2.has_value()) {
    return std::nullopt;
  }
  std::optional<std::string> response;
  std::string count;
  if (challenge_.qop_auth) {
    ++nonce_count_;
    constexpr std::string_view kDigits = "0123456789abcdef";
    for (int shift = 28; shift >= 0; shift -= 4) {
      count.push_back(kDigits[(nonce_count_ >> shift) & 0xF]);
    }
    response = hash(*ha1 + ":" + challenge_.nonce + ":" + count + ":" +
                    client_nonce_ + ":auth:" + *ha2);
  } else {
    response = hash(*ha1 + ":" + challenge_.nonce + ":" + *ha2);
  }
  if (!response.has_value()) {
    return std::nullopt;
  }
  std::string header =
      "Digest username=" + Quote(credentials_.Username()) +
      ", realm=" + Quote(challenge_.realm) +
      ", nonce=" + Quote(challenge_.nonce) + ", uri=" + Quote(uri) +
      ", response=" + Quote(*response) +
      ", algorithm=" + std::string(AlgorithmName(challenge_.algorithm));
  if (!challenge_.opaque.empty()) {
    header += ", opaque=" + Quote(challenge_.opaque);
  }
  if (challenge_.qop_auth) {
    header += ", qop=auth, nc=" + count + ", cnonce=" + Quote(client_nonce_);
  }
  return header;
}

}
