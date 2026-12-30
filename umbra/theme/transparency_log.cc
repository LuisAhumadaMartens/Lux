#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "json_access.h"
#include "penumbra/interface/crypto_provider.h"
#include "signature_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme::signature {

namespace {

using Object = base::JsonValue::Object;

constexpr std::string_view kKind = "hashedrekord";
constexpr std::string_view kSignaturePrefix = "\xe2\x80\x94 ";
constexpr std::size_t kKeyHintBytes = 4;
constexpr std::size_t kMaxNoteSignatures = 16;
constexpr std::size_t kHashBytes = 32;

struct NoteSignature {
  std::string_view name;
  ByteVector bytes;
};

struct Checkpoint {
  std::string_view text;
  std::string_view origin;
  std::int64_t size = 0;
  ByteVector root;
  std::vector<NoteSignature> signatures;
};

std::string_view TakeLine(std::string_view& text) {
  const std::size_t end = text.find('\n');
  const std::string_view line = text.substr(0, end);
  text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
  return line;
}

bool ReadNoteSignatures(std::string_view lines, Checkpoint& checkpoint) {
  if (lines.empty() || lines.back() != '\n') {
    return false;
  }
  while (!lines.empty()) {
    std::string_view line = TakeLine(lines);
    if (!line.starts_with(kSignaturePrefix) ||
        checkpoint.signatures.size() >= kMaxNoteSignatures) {
      return false;
    }
    line.remove_prefix(kSignaturePrefix.size());
    const std::size_t space = line.find(' ');
    if (space == 0 || space == std::string_view::npos) {
      return false;
    }
    std::optional<ByteVector> bytes = DecodeBase64(line.substr(space + 1));
    if (!bytes || bytes->size() <= kKeyHintBytes) {
      return false;
    }
    checkpoint.signatures.push_back(
        {.name = line.substr(0, space), .bytes = *std::move(bytes)});
  }
  return true;
}

std::optional<Checkpoint> ReadCheckpoint(std::string_view envelope) {
  const std::size_t gap = envelope.find("\n\n");
  if (gap == std::string_view::npos) {
    return std::nullopt;
  }
  Checkpoint checkpoint;
  checkpoint.text = envelope.substr(0, gap + 1);
  std::string_view body = checkpoint.text;
  checkpoint.origin = TakeLine(body);
  const std::string_view size = TakeLine(body);
  std::optional<ByteVector> root = DecodeBase64(TakeLine(body));
  if (checkpoint.origin.empty() || !absl::SimpleAtoi(size, &checkpoint.size) ||
      checkpoint.size < 0 || absl::StrCat(checkpoint.size) != size || !root ||
      root->size() != kHashBytes ||
      !ReadNoteSignatures(envelope.substr(gap + 2), checkpoint)) {
    return std::nullopt;
  }
  checkpoint.root = *std::move(root);
  return checkpoint;
}

bool NamesLog(std::string_view origin, std::string_view name) {
  return origin == name || (origin.starts_with(name) &&
                            origin.substr(name.size()).starts_with(" - "));
}

Finding VerifyCheckpoint(penumbra::CryptoProvider& crypto,
                         const SigstoreInclusionProof& proof,
                         const TrustedLog& log) {
  constexpr std::string_view kRule = "checkpoint";
  const std::optional<Checkpoint> checkpoint = ReadCheckpoint(proof.checkpoint);
  if (!checkpoint) {
    return Broken(kRule, "the log checkpoint cannot be read");
  }
  if (checkpoint->size != proof.tree_size ||
      !SameBytes(checkpoint->root, proof.root_hash)) {
    return Broken(kRule,
                  "the log checkpoint is for another tree than the proof");
  }
  if (log.id.size() < kKeyHintBytes) {
    return Unsupported("the log has an identifier that cannot be matched");
  }
  const Bytes hint = Bytes(log.id).first(kKeyHintBytes);
  Finding result = Broken(kRule, "the log did not sign the checkpoint");
  for (const NoteSignature& signature : checkpoint->signatures) {
    const Bytes bytes(signature.bytes);
    if (!NamesLog(checkpoint->origin, signature.name) ||
        !SameBytes(bytes.first(kKeyHintBytes), hint)) {
      continue;
    }
    result = VerifyWithLogKey(crypto, log, AsBytes(checkpoint->text),
                              bytes.subspan(kKeyHintBytes), kRule,
                              "the signature of the log on the checkpoint");
    if (result.Passed()) {
      return result;
    }
  }
  return result;
}

std::optional<ByteVector> HashNode(penumbra::CryptoProvider& crypto,
                                   std::uint8_t prefix, Bytes left,
                                   Bytes right) {
  ByteVector input;
  input.reserve(1 + left.size() + right.size());
  input.push_back(prefix);
  input.insert(input.end(), left.begin(), left.end());
  input.insert(input.end(), right.begin(), right.end());
  return Hash(crypto, Digest::kSha256, input);
}

Finding VerifyInclusion(penumbra::CryptoProvider& crypto,
                        const SigstoreLogEntry& entry,
                        const SigstoreInclusionProof& proof) {
  constexpr std::string_view kRule = "inclusion_proof";
  if (proof.log_index >= proof.tree_size) {
    return Broken(kRule, "the inclusion proof names a leaf outside the tree");
  }
  std::optional<ByteVector> node = HashNode(crypto, 0, entry.body, {});
  auto index = static_cast<std::uint64_t>(proof.log_index);
  std::uint64_t last = static_cast<std::uint64_t>(proof.tree_size) - 1;
  for (const ByteVector& sibling : proof.hashes) {
    if (!node) {
      break;
    }
    if (last == 0) {
      return Broken(kRule, "the inclusion proof is longer than the tree");
    }
    if ((index & 1U) != 0 || index == last) {
      node = HashNode(crypto, 1, sibling, *node);
      while ((index & 1U) == 0 && index != 0) {
        index >>= 1U;
        last >>= 1U;
      }
    } else {
      node = HashNode(crypto, 1, *node, sibling);
    }
    index >>= 1U;
    last >>= 1U;
  }
  if (!node) {
    return Unsupported("this platform cannot compute SHA-256");
  }
  if (last != 0 || !SameBytes(*node, proof.root_hash)) {
    return Broken(kRule,
                  "the inclusion proof does not lead to the root of the log");
  }
  return {};
}

Finding VerifyEntryTimestamp(penumbra::CryptoProvider& crypto,
                             const SigstoreLogEntry& entry,
                             const TrustedLog& log) {
  const std::string body(entry.body.begin(), entry.body.end());
  const std::string id(entry.log_id.begin(), entry.log_id.end());
  const std::string payload = absl::StrCat(
      R"({"body":")", absl::Base64Escape(body), R"(","integratedTime":)",
      entry.integrated_time, R"(,"logID":")", absl::BytesToHexString(id),
      R"(","logIndex":)", entry.log_index, "}");
  return VerifyWithLogKey(crypto, log, AsBytes(payload),
                          entry.signed_entry_timestamp, "entry_timestamp",
                          "the signed entry timestamp of the log");
}

const Object* Path(const Object* object, std::string_view first,
                   std::string_view second = {}) {
  const Object* child =
      object == nullptr ? nullptr : AsObject(Member(*object, first));
  if (second.empty() || child == nullptr) {
    return child;
  }
  return AsObject(Member(*child, second));
}

std::string Text(const Object* object, std::string_view name) {
  const std::string* text =
      object == nullptr ? nullptr : AsString(Member(*object, name));
  return text == nullptr ? std::string() : *text;
}

bool SameEncoded(const std::string& base64, Bytes expected) {
  const std::optional<ByteVector> bytes = DecodeBase64(base64);
  return bytes.has_value() && SameBytes(*bytes, expected);
}

bool SamePemCertificate(const std::string& base64, Bytes expected) {
  std::string pem;
  if (!absl::Base64Unescape(base64, &pem)) {
    return false;
  }
  constexpr std::string_view kBegin = "-----BEGIN CERTIFICATE-----";
  constexpr std::string_view kEnd = "-----END CERTIFICATE-----";
  const std::string_view trimmed = absl::StripAsciiWhitespace(pem);
  if (!trimmed.starts_with(kBegin) || !trimmed.ends_with(kEnd) ||
      trimmed.size() < kBegin.size() + kEnd.size()) {
    return false;
  }
  const std::string inner = absl::StrReplaceAll(
      trimmed.substr(kBegin.size(),
                     trimmed.size() - kBegin.size() - kEnd.size()),
      {{"\n", ""}, {"\r", ""}});
  return SameEncoded(inner, expected);
}

bool RecordsFirstForm(const Object& spec, const SigstoreBundle& bundle,
                      Bytes artefact_digest) {
  const Object* hash = Path(&spec, "data", "hash");
  const Object* signature = Path(&spec, "signature");
  const std::string algorithm = Text(hash, "algorithm");
  const std::string digest(artefact_digest.begin(), artefact_digest.end());
  return (bundle.digest_algorithm == "SHA2_256" ? algorithm == "sha256"
                                                : algorithm == "sha384") &&
         Text(hash, "value") == absl::BytesToHexString(digest) &&
         SameEncoded(Text(signature, "content"), bundle.signature) &&
         SamePemCertificate(Text(Path(signature, "publicKey"), "content"),
                            bundle.certificate);
}

bool RecordsSecondForm(const Object& spec, const SigstoreBundle& bundle,
                       Bytes artefact_digest) {
  const Object* record = Path(&spec, "hashedRekordV002");
  const Object* data = Path(record, "data");
  const Object* signature = Path(record, "signature");
  return Text(data, "algorithm") == bundle.digest_algorithm &&
         SameEncoded(Text(data, "digest"), artefact_digest) &&
         SameEncoded(Text(signature, "content"), bundle.signature) &&
         SameEncoded(
             Text(Path(signature, "verifier", "x509Certificate"), "rawBytes"),
             bundle.certificate);
}

}

Finding CheckLogEntryRecords(const SigstoreLogEntry& entry,
                             const SigstoreBundle& bundle,
                             Bytes artefact_digest) {
  constexpr std::string_view kRule = "log_entry";
  const bool first = entry.version == "0.0.1";
  if (entry.kind != kKind || (!first && entry.version != "0.0.2")) {
    return Unsupported(absl::StrCat("the log entry is a ", entry.kind, " ",
                                    entry.version,
                                    ", which this player does not evaluate"));
  }
  const std::string_view text(reinterpret_cast<const char*>(entry.body.data()),
                              entry.body.size());
  const absl::StatusOr<base::JsonValue> document = base::ParseJson(
      text, base::JsonLimits{.max_nesting = 12, .max_entries = 64});
  const Object* root = document.ok() ? AsObject(&*document) : nullptr;
  const Object* spec = Path(root, "spec");
  if (spec == nullptr || Text(root, "kind") != entry.kind ||
      Text(root, "apiVersion") != entry.version) {
    return Broken(kRule, "the log entry is not the kind it claims to be");
  }
  const bool records = first
                           ? RecordsFirstForm(*spec, bundle, artefact_digest)
                           : RecordsSecondForm(*spec, bundle, artefact_digest);
  if (!records) {
    return Broken(kRule,
                  "the log entry records another signature, certificate or "
                  "digest than this bundle has");
  }
  return {};
}

Finding VerifyLogEntry(penumbra::CryptoProvider& crypto,
                       const SigstoreLogEntry& entry, const TrustedLog& log,
                       std::optional<Time>& integrated) {
  if (!entry.proof.has_value()) {
    return Broken("inclusion_proof", "the log entry has no inclusion proof");
  }
  Finding finding = VerifyInclusion(crypto, entry, *entry.proof);
  if (finding.Passed()) {
    finding = VerifyCheckpoint(crypto, *entry.proof, log);
  }
  if (!finding.Passed() || entry.signed_entry_timestamp.empty()) {
    return finding;
  }
  finding = VerifyEntryTimestamp(crypto, entry, log);
  if (finding.Passed()) {
    integrated = Time{std::chrono::seconds{entry.integrated_time}};
  }
  return finding;
}

}
