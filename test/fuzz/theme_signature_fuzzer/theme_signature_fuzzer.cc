#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "signature_support.h"
#include "umbra/base/x509_certificate.h"
#include "umbra/theme/signature_verifier.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/trust_snapshot.h"

namespace {

namespace theme = umbra::theme;
namespace signature = umbra::theme::signature;

class AgreeableProvider final : public penumbra::CryptoProvider {
 public:
  std::unique_ptr<penumbra::Aes128CbcDecryptor> CreateAes128CbcDecryptor(
      std::span<const std::uint8_t> key,
      std::span<const std::uint8_t> iv) override {
    static_cast<void>(key);
    static_cast<void>(iv);
    return nullptr;
  }

  penumbra::CryptoResult ComputeHash(
      penumbra::HashAlgorithm algorithm,
      std::span<const std::uint8_t> data) override {
    std::uint32_t state = 2166136261U;
    for (const std::uint8_t value : data) {
      state = (state ^ value) * 16777619U;
    }
    penumbra::CryptoResult result;
    const std::size_t size =
        algorithm == penumbra::HashAlgorithm::kSha384 ? 48 : 32;
    for (std::size_t index = 0; index < size; ++index) {
      state = (state ^ static_cast<std::uint32_t>(index)) * 16777619U;
      result.bytes.push_back(static_cast<std::uint8_t>(state >> 24U));
    }
    result.ok = true;
    return result;
  }

  penumbra::SignatureVerdict VerifySignature(
      penumbra::SignatureAlgorithm algorithm,
      std::span<const std::uint8_t> public_key,
      std::span<const std::uint8_t> message,
      std::span<const std::uint8_t> signed_with) override {
    static_cast<void>(algorithm);
    static_cast<void>(public_key);
    static_cast<void>(message);
    return !signed_with.empty() && (signed_with.back() & 1U) == 0
               ? penumbra::SignatureVerdict::kValid
               : penumbra::SignatureVerdict::kInvalidSignature;
  }
};

const theme::TrustSnapshot& SnapshotOfTheBuild() {
  static const theme::TrustSnapshot* const snapshot = new theme::TrustSnapshot(
      theme::ReadTrustSnapshot(theme::EmbeddedTrustSnapshotJson())
          .snapshot.value_or(theme::TrustSnapshot{}));
  return *snapshot;
}

void RunEachStep(const theme::SigstoreBundle& bundle,
                 const theme::TrustSnapshot& snapshot,
                 penumbra::CryptoProvider& crypto) {
  std::vector<signature::Time> times;
  for (const theme::SigstoreLogEntry& entry : bundle.entries) {
    static_cast<void>(
        signature::CheckLogEntryRecords(entry, bundle, bundle.digest));
    for (const theme::TrustedLog& log : snapshot.logs) {
      std::optional<signature::Time> integrated;
      static_cast<void>(
          signature::VerifyLogEntry(crypto, entry, log, integrated));
      if (integrated.has_value()) {
        times.push_back(*integrated);
      }
    }
  }
  for (const theme::ByteVector& token : bundle.timestamps) {
    signature::Time time;
    if (signature::VerifyTimestamp(crypto, token, bundle.signature, snapshot,
                                   time)
            .Passed()) {
      times.push_back(time);
    }
  }
  if (times.empty()) {
    times.emplace_back();
  }
  if (const std::optional<umbra::base::X509Certificate> leaf =
          umbra::base::ReadX509Certificate(bundle.certificate)) {
    static_cast<void>(
        signature::VerifyCertificate(crypto, *leaf, snapshot, times));
  }
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const std::size_t cut = input.find('\0');
  const std::string_view signed_with = input.substr(0, cut);
  theme::TrustSnapshot snapshot = SnapshotOfTheBuild();
  if (cut != std::string_view::npos) {
    theme::TrustSnapshotRead read =
        theme::ReadTrustSnapshot(input.substr(cut + 1));
    if (read.snapshot.has_value()) {
      snapshot = *std::move(read.snapshot);
    }
  }
  AgreeableProvider crypto;
  static_cast<void>(theme::VerifyThemeSignature("a theme bundle", signed_with,
                                                snapshot, crypto));
  const theme::SigstoreBundleRead read = theme::ReadSigstoreBundle(signed_with);
  if (read.form == theme::SigstoreForm::kMessageSignature) {
    RunEachStep(read.bundle, snapshot, crypto);
  }
  return 0;
}
