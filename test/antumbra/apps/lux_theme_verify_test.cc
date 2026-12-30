#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ios>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "sigstore_test_authority.h"
#include "theme_tool.h"

namespace lux::theme_tool {
namespace {

using umbra::theme::testing_support::SignRequest;
using umbra::theme::testing_support::SigstoreTestAuthority;
using umbra::theme::testing_support::Tamper;

constexpr std::string_view kBundle = "the bytes of a packed theme";

struct Outcome {
  int status = 0;
  std::string out;
  std::string err;
};

class ThemeToolVerifyTest : public testing::Test {
 protected:
  void SetUp() override {
    static std::atomic<int> counter{0};
    root_ = std::filesystem::temp_directory_path() /
            absl::StrCat(
                "lux-theme-verify-",
                std::chrono::steady_clock::now().time_since_epoch().count(),
                "-", counter++);
    std::filesystem::remove_all(root_);
    std::filesystem::create_directories(root_);
    bundle_ = Write("dusk-1.0.0.lux", kBundle);
    trust_ = Write("trust.json", authority_.TrustSnapshot());
  }

  void TearDown() override { std::filesystem::remove_all(root_); }

  void Store(std::string_view name, std::string_view content) const {
    std::ofstream(root_ / name, std::ios::binary) << content;
  }

  [[nodiscard]] std::string Write(std::string_view name,
                                  std::string_view content) const {
    Store(name, content);
    return (root_ / name).string();
  }

  void SignBeside(const SignRequest& request = {}) const {
    Store("dusk-1.0.0.lux.sigstore.json", authority_.Sign(kBundle, request));
  }

  Outcome Run(std::vector<std::string> arguments) {
    std::vector<std::string_view> views(arguments.begin(), arguments.end());
    std::ostringstream out;
    std::ostringstream err;
    Outcome outcome;
    outcome.status = lux::theme_tool::Run(
        views, Environment{.out = &out, .err = &err, .crypto = &crypto_});
    outcome.out = out.str();
    outcome.err = err.str();
    return outcome;
  }

  std::filesystem::path root_;
  std::string bundle_;
  std::string trust_;
  SigstoreTestAuthority authority_;
  penumbra::desktop::OpenSslCryptoProvider crypto_;
};

TEST_F(ThemeToolVerifyTest, VerifyNamesThePublisherAndTheSigningTime) {
  SignBeside();
  const Outcome outcome = Run({"verify", "--trust", trust_, bundle_});

  EXPECT_EQ(outcome.status, kExitOk) << outcome.err;
  EXPECT_EQ(outcome.out,
            absl::StrCat(bundle_,
                         ": verified, published by github.com/aurora-themes "
                         "(https://token.actions.githubusercontent.com 424242)"
                         ", signed at 2026-06-01T12:00:30Z\n"));
  EXPECT_TRUE(outcome.err.empty()) << outcome.err;
}

TEST_F(ThemeToolVerifyTest, VerifyReadsANamedSignatureAndPrintsJson) {
  const std::string signature = Write(
      "elsewhere.json",
      authority_.Sign(kBundle, SigstoreTestAuthority::Official("v3.1.0")));
  const Outcome outcome = Run({"verify", "--json", "--signature", signature,
                               "--trust", trust_, bundle_});

  EXPECT_EQ(outcome.status, kExitOk) << outcome.out;
  EXPECT_TRUE(absl::StrContains(outcome.out, R"("state":"lux_official")"))
      << outcome.out;
  EXPECT_TRUE(absl::StrContains(outcome.out,
                                R"("publisher":"github.com/lux-official")"))
      << outcome.out;
  EXPECT_TRUE(absl::StrContains(
      outcome.out,
      R"("identity":"https://token.actions.githubusercontent.com 2002")"))
      << outcome.out;
  EXPECT_TRUE(
      absl::StrContains(outcome.out, R"("signedAt":"2026-06-01T12:00:30Z")"))
      << outcome.out;
  EXPECT_TRUE(absl::StrContains(outcome.out, R"("reason":"")")) << outcome.out;
  EXPECT_TRUE(absl::StrContains(outcome.out, R"("errors":0)")) << outcome.out;
}

TEST_F(ThemeToolVerifyTest, VerifyRejectsAnAlteredBundleOrSignature) {
  SignBeside();
  Store("dusk-1.0.0.lux", "the bytes of a packed themf");
  const Outcome altered = Run({"verify", "--trust", trust_, bundle_});
  EXPECT_EQ(altered.status, kExitRejected);
  EXPECT_TRUE(absl::StrContains(altered.err, "[theme.signature.digest]"))
      << altered.err;
  EXPECT_TRUE(altered.out.empty()) << altered.out;

  Store("dusk-1.0.0.lux", kBundle);
  SignRequest request;
  request.tamper = Tamper::kProofHash;
  SignBeside(request);
  const Outcome forged = Run({"verify", "--json", "--trust", trust_, bundle_});
  EXPECT_EQ(forged.status, kExitRejected);
  EXPECT_TRUE(absl::StrContains(forged.out,
                                R"("rule":"theme.signature.inclusion_proof")"))
      << forged.out;
  EXPECT_TRUE(absl::StrContains(forged.out, R"("state":"unverified")"))
      << forged.out;
}

TEST_F(ThemeToolVerifyTest, VerifyReportsAnAuthorityTheSnapshotDoesNotTrust) {
  SignBeside();
  const Outcome text = Run({"verify", bundle_});
  EXPECT_EQ(text.status, kExitRejected);
  EXPECT_TRUE(absl::StrContains(text.err, "is unverified (issuer_unknown)"))
      << text.err;
  EXPECT_TRUE(text.out.empty()) << text.out;

  const Outcome json = Run({"verify", "--json", bundle_});
  EXPECT_EQ(json.status, kExitRejected);
  EXPECT_TRUE(absl::StrContains(json.out, R"("state":"unverified")"))
      << json.out;
  EXPECT_TRUE(absl::StrContains(json.out, R"("reason":"issuer_unknown")"))
      << json.out;
  EXPECT_TRUE(absl::StrContains(json.out, R"("errors":0)")) << json.out;
}

TEST_F(ThemeToolVerifyTest, VerifyNeedsFilesItCanRead) {
  const Outcome unsigned_bundle = Run({"verify", "--trust", trust_, bundle_});
  EXPECT_EQ(unsigned_bundle.status, kExitUsage);
  EXPECT_TRUE(absl::StrContains(unsigned_bundle.err, "[theme.input.read]"))
      << unsigned_bundle.err;

  SignBeside();
  const Outcome untrusted =
      Run({"verify", "--trust", (root_ / "absent.json").string(), bundle_});
  EXPECT_EQ(untrusted.status, kExitUsage);

  const std::string broken = Write("broken.json", "{}");
  const Outcome unread = Run({"verify", "--trust", broken, bundle_});
  EXPECT_EQ(unread.status, kExitRejected);
  EXPECT_TRUE(absl::StrContains(unread.err, "[theme.trust.read]"))
      << unread.err;

  EXPECT_EQ(Run({"verify"}).status, kExitUsage);
  EXPECT_EQ(Run({"verify", "--signature"}).status, kExitUsage);
  EXPECT_EQ(Run({"verify", "--strict", bundle_}).status, kExitUsage);
  EXPECT_EQ(Run({"check", "--trust", trust_, bundle_}).status, kExitUsage);
}

}
}
