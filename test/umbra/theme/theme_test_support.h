#ifndef UMBRA_THEME_TEST_THEME_TEST_SUPPORT_H_
#define UMBRA_THEME_TEST_THEME_TEST_SUPPORT_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme::testing_support {

inline ThemeFiles MinimalTheme() {
  return ThemeFiles{
      {"LICENCE", "Licensed for tests.\n"},
      {"icons/play.svg", R"(<svg viewBox="0 0 24 24"/>)"},
      {"theme.json",
       R"({"id":"cat.example.dusk","name":"Dusk","version":"1.0.0"})"},
      {"tokens/base.tokens.json",
       R"({"color":{"accent":{"$type":"color","$value":"{color.base}"},)"
       R"("base":{"$type":"color","$value":"#112233"}}})"},
  };
}

inline bool HasRule(const std::vector<Diagnostic>& diagnostics,
                    const std::string& rule,
                    Severity severity = Severity::kError) {
  return std::ranges::any_of(diagnostics, [&](const Diagnostic& diagnostic) {
    return diagnostic.rule == rule && diagnostic.severity == severity;
  });
}

inline std::string Describe(const std::vector<Diagnostic>& diagnostics) {
  std::string text;
  for (const Diagnostic& diagnostic : diagnostics) {
    text += diagnostic.rule + " " + diagnostic.file + " " + diagnostic.member +
            ": " + diagnostic.message + "\n";
  }
  return text;
}

class RecordingProvider : public penumbra::CryptoProvider {
 public:
  explicit RecordingProvider(bool available = true) : available_(available) {}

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
    algorithm_ = algorithm;
    input.assign(data.begin(), data.end());
    penumbra::CryptoResult result;
    result.ok = available_;
    std::uint8_t sum = 0;
    for (const std::uint8_t value : data) {
      sum = static_cast<std::uint8_t>(sum + value);
    }
    for (std::size_t index = 0; index < 32; ++index) {
      result.bytes.push_back(static_cast<std::uint8_t>(sum + index));
    }
    return result;
  }

  [[nodiscard]] penumbra::HashAlgorithm Algorithm() const { return algorithm_; }

  std::vector<std::uint8_t> input;

 private:
  bool available_;
  penumbra::HashAlgorithm algorithm_ = penumbra::HashAlgorithm::kMd5;
};

}

#endif
