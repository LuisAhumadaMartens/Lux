#include "signature_check.h"

#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/library.h"
#include "umbra/theme/signature_verifier.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/trust_snapshot.h"

namespace lux::theme_tool {
namespace {

namespace theme = umbra::theme;

std::string FormatTime(std::chrono::sys_seconds time) {
  const std::chrono::sys_days day =
      std::chrono::floor<std::chrono::sys_days::duration>(time);
  const std::chrono::year_month_day date(day);
  const std::chrono::hh_mm_ss clock(time - day);
  return absl::StrCat(
      absl::Dec(static_cast<int>(date.year()), absl::kZeroPad4), "-",
      absl::Dec(static_cast<unsigned>(date.month()), absl::kZeroPad2), "-",
      absl::Dec(static_cast<unsigned>(date.day()), absl::kZeroPad2), "T",
      absl::Dec(clock.hours().count(), absl::kZeroPad2), ":",
      absl::Dec(clock.minutes().count(), absl::kZeroPad2), ":",
      absl::Dec(clock.seconds().count(), absl::kZeroPad2), "Z");
}

}

SignatureCheck CheckSignature(std::string_view bundle,
                              std::string_view signature,
                              std::string_view trust_snapshot,
                              penumbra::CryptoProvider& crypto,
                              std::vector<theme::Diagnostic>& diagnostics) {
  SignatureCheck check;
  check.state = std::string(
      theme::PublisherStateName(theme::PublisherState::kUnverified));
  theme::TrustSnapshotRead trust = theme::ReadTrustSnapshot(
      trust_snapshot.empty() ? theme::EmbeddedTrustSnapshotJson()
                             : trust_snapshot);
  if (!trust.snapshot.has_value()) {
    theme::Report(
        diagnostics, theme::Severity::kError, "theme.trust.read", "", "",
        absl::StrCat("the trust snapshot cannot be read: ", trust.problem));
    return check;
  }
  theme::SignatureReport report =
      theme::VerifyThemeSignature(bundle, signature, *trust.snapshot, crypto);
  check.reason = report.reason;
  if (report.outcome != theme::SignatureOutcome::kVerified) {
    theme::Report(diagnostics,
                  report.outcome == theme::SignatureOutcome::kBroken
                      ? theme::Severity::kError
                      : theme::Severity::kWarning,
                  absl::StrCat("theme.signature.", report.reason), "", "",
                  std::move(report.message));
    return check;
  }
  check.verified = true;
  check.state = std::string(theme::PublisherStateName(
      report.official ? theme::PublisherState::kLuxOfficial
                      : theme::PublisherState::kVerified));
  check.identity = std::move(report.identity);
  check.publisher = std::move(report.publisher);
  check.signed_at = FormatTime(report.signed_at);
  return check;
}

}
