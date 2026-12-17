#ifndef PENUMBRA_PROTOCOL_RTSP_AUTH_H_
#define PENUMBRA_PROTOCOL_RTSP_AUTH_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace penumbra::protocol {

enum class RtspAuthScheme {
  kBasic,
  kDigest,
};

enum class DigestHashFunction {
  kMd5,
  kSha256,
};

class DigestHasher {
 public:
  virtual ~DigestHasher() = default;
  [[nodiscard]] virtual std::optional<std::vector<uint8_t>> Hash(
      DigestHashFunction function, std::span<const uint8_t> data) = 0;
};

enum class DigestAlgorithm {
  kMd5,
  kMd5Session,
  kSha256,
  kSha256Session,
};

struct RtspAuthChallenge {
  RtspAuthScheme scheme = RtspAuthScheme::kBasic;
  std::string realm;
  std::string nonce;
  std::string opaque;
  DigestAlgorithm algorithm = DigestAlgorithm::kMd5;
  bool qop_auth = false;
  bool stale = false;
};

class RtspCredentials {
 public:
  RtspCredentials() = default;
  RtspCredentials(std::string username, std::string password)
      : username_(std::move(username)), password_(std::move(password)) {}

  [[nodiscard]] const std::string& Username() const { return username_; }
  [[nodiscard]] const std::string& Password() const { return password_; }
  [[nodiscard]] bool empty() const {
    return username_.empty() && password_.empty();
  }

 private:
  std::string username_;
  std::string password_;
};

[[nodiscard]] std::optional<RtspAuthChallenge> ChooseAuthChallenge(
    const std::vector<std::string_view>& header_values);

class RtspAuthenticator {
 public:
  RtspAuthenticator(RtspAuthChallenge challenge, RtspCredentials credentials,
                    std::string client_nonce,
                    std::shared_ptr<DigestHasher> hasher);

  [[nodiscard]] bool CanAuthorize() const;

  [[nodiscard]] std::optional<std::string> Authorize(std::string_view method,
                                                     std::string_view uri);

  [[nodiscard]] const RtspAuthChallenge& Challenge() const {
    return challenge_;
  }

 private:
  RtspAuthChallenge challenge_;
  RtspCredentials credentials_;
  std::string client_nonce_;
  std::shared_ptr<DigestHasher> hasher_;
  uint32_t nonce_count_ = 0;
};

[[nodiscard]] std::string EncodeBase64(std::string_view data);

}

#endif
