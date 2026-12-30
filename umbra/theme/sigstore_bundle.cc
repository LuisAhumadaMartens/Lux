#include "umbra/theme/sigstore_bundle.h"

#include <algorithm>
#include <array>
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
#include "json_access.h"
#include "umbra/base/json.h"

namespace umbra::theme {

namespace {

using Object = base::JsonValue::Object;

constexpr std::array<std::string_view, 2> kMediaTypes = {
    "application/vnd.dev.sigstore.bundle.v0.3+json",
    "application/vnd.dev.sigstore.bundle+json;version=0.3"};
constexpr std::size_t kMaxCertificateBytes = 16384;
constexpr std::size_t kMaxSignatureBytes = 1024;
constexpr std::size_t kMaxDigestBytes = 64;
constexpr std::size_t kMaxLogIdBytes = 64;
constexpr std::size_t kMaxBodyBytes = 65536;
constexpr std::size_t kMaxCheckpointBytes = 16384;
constexpr std::size_t kMaxTimestampBytes = 16384;
constexpr std::size_t kMaxNameBytes = 64;
constexpr std::size_t kHashBytes = 32;

struct Reader {
  SigstoreBundleRead result;
  bool failed = false;

  void Fail(std::string_view member, std::string_view problem) {
    if (!failed) {
      failed = true;
      result.problem = absl::StrCat(member, " ", problem);
    }
  }
};

std::optional<ByteVector> Bytes(Reader& reader, const Object& object,
                                std::string_view name, std::size_t minimum,
                                std::size_t maximum) {
  const std::string* text = AsString(Member(object, name));
  if (text == nullptr) {
    reader.Fail(name, "is missing or is not a string");
    return std::nullopt;
  }
  std::optional<ByteVector> bytes = DecodeBase64(*text);
  if (!bytes.has_value()) {
    reader.Fail(name, "is not base64");
    return std::nullopt;
  }
  if (bytes->size() < minimum || bytes->size() > maximum) {
    reader.Fail(name, "has a length outside what a bundle may carry");
    return std::nullopt;
  }
  return bytes;
}

std::optional<std::int64_t> Integer(Reader& reader, const Object& object,
                                    std::string_view name) {
  const base::JsonValue* value = Member(object, name);
  if (value == nullptr) {
    return 0;
  }
  std::optional<std::int64_t> number = AsInteger(value);
  if (const std::string* text = AsString(value)) {
    std::int64_t parsed = 0;
    if (absl::SimpleAtoi(*text, &parsed) && absl::StrCat(parsed) == *text) {
      number = parsed;
    }
  }
  if (!number.has_value() || *number < 0) {
    reader.Fail(name, "is not a whole number of zero or more");
    return std::nullopt;
  }
  return number;
}

std::optional<std::string> Text(Reader& reader, const Object& object,
                                std::string_view name, std::size_t maximum) {
  const std::string* text = AsString(Member(object, name));
  if (text == nullptr || text->empty() || text->size() > maximum) {
    reader.Fail(name, "is missing, empty or too long");
    return std::nullopt;
  }
  return *text;
}

const Object* Child(Reader& reader, const Object& object,
                    std::string_view name) {
  const Object* child = AsObject(Member(object, name));
  if (child == nullptr) {
    reader.Fail(name, "is missing or is not an object");
  }
  return child;
}

std::optional<SigstoreInclusionProof> ReadProof(Reader& reader,
                                                const Object& object) {
  SigstoreInclusionProof proof;
  const std::optional<std::int64_t> index = Integer(reader, object, "logIndex");
  const std::optional<std::int64_t> size = Integer(reader, object, "treeSize");
  std::optional<ByteVector> root =
      Bytes(reader, object, "rootHash", kHashBytes, kHashBytes);
  const Object* checkpoint = Child(reader, object, "checkpoint");
  if (!index || !size || !root || checkpoint == nullptr) {
    return std::nullopt;
  }
  std::optional<std::string> envelope =
      Text(reader, *checkpoint, "envelope", kMaxCheckpointBytes);
  if (!envelope) {
    return std::nullopt;
  }
  const base::JsonValue* listed = Member(object, "hashes");
  const base::JsonValue::Array* hashes = AsArray(listed);
  if ((listed != nullptr && hashes == nullptr) ||
      (hashes != nullptr && hashes->size() > kMaxSigstoreProofHashes)) {
    reader.Fail("hashes", "is not a list of at most 64 hashes");
    return std::nullopt;
  }
  if (hashes != nullptr) {
    for (const base::JsonValue& item : *hashes) {
      const std::string* text = AsString(&item);
      std::optional<ByteVector> hash =
          text == nullptr ? std::nullopt : DecodeBase64(*text);
      if (!hash || hash->size() != kHashBytes) {
        reader.Fail("hashes", "holds a value that is not a SHA-256 hash");
        return std::nullopt;
      }
      proof.hashes.push_back(*std::move(hash));
    }
  }
  proof.log_index = *index;
  proof.tree_size = *size;
  proof.root_hash = *std::move(root);
  proof.checkpoint = *std::move(envelope);
  return proof;
}

std::optional<SigstoreLogEntry> ReadEntry(Reader& reader,
                                          const Object& object) {
  SigstoreLogEntry entry;
  const std::optional<std::int64_t> index = Integer(reader, object, "logIndex");
  const std::optional<std::int64_t> time =
      Integer(reader, object, "integratedTime");
  const Object* log = Child(reader, object, "logId");
  const Object* kind = Child(reader, object, "kindVersion");
  std::optional<ByteVector> body =
      Bytes(reader, object, "canonicalizedBody", 1, kMaxBodyBytes);
  if (!index || !time || log == nullptr || kind == nullptr || !body) {
    return std::nullopt;
  }
  std::optional<ByteVector> id =
      Bytes(reader, *log, "keyId", 1, kMaxLogIdBytes);
  std::optional<std::string> name = Text(reader, *kind, "kind", kMaxNameBytes);
  std::optional<std::string> version =
      Text(reader, *kind, "version", kMaxNameBytes);
  if (!id || !name || !version) {
    return std::nullopt;
  }
  if (const base::JsonValue* promise = Member(object, "inclusionPromise")) {
    const Object* fields = AsObject(promise);
    if (fields == nullptr) {
      reader.Fail("inclusionPromise", "is not an object");
      return std::nullopt;
    }
    std::optional<ByteVector> signature =
        Bytes(reader, *fields, "signedEntryTimestamp", 1, kMaxSignatureBytes);
    if (!signature) {
      return std::nullopt;
    }
    entry.signed_entry_timestamp = *std::move(signature);
  }
  if (const base::JsonValue* proof = Member(object, "inclusionProof")) {
    const Object* fields = AsObject(proof);
    if (fields == nullptr) {
      reader.Fail("inclusionProof", "is not an object");
      return std::nullopt;
    }
    entry.proof = ReadProof(reader, *fields);
    if (!entry.proof) {
      return std::nullopt;
    }
  }
  entry.log_index = *index;
  entry.integrated_time = *time;
  entry.log_id = *std::move(id);
  entry.kind = *std::move(name);
  entry.version = *std::move(version);
  entry.body = *std::move(body);
  return entry;
}

template <typename Item, typename Read>
bool ReadList(Reader& reader, const Object& object, std::string_view name,
              std::size_t maximum, std::vector<Item>& out, Read read) {
  const base::JsonValue* listed = Member(object, name);
  if (listed == nullptr) {
    return true;
  }
  const base::JsonValue::Array* items = AsArray(listed);
  if (items == nullptr || items->size() > maximum) {
    reader.Fail(name, "is not a list, or lists more than a bundle may carry");
    return false;
  }
  for (const base::JsonValue& item : *items) {
    const Object* fields = AsObject(&item);
    if (fields == nullptr) {
      reader.Fail(name, "holds a value that is not an object");
      return false;
    }
    std::optional<Item> value = read(reader, *fields);
    if (!value) {
      return false;
    }
    out.push_back(*std::move(value));
  }
  return true;
}

std::optional<ByteVector> ReadTimestamp(Reader& reader, const Object& object) {
  return Bytes(reader, object, "signedTimestamp", 1, kMaxTimestampBytes);
}

bool ReadMaterial(Reader& reader, const Object& material) {
  SigstoreBundle& bundle = reader.result.bundle;
  const Object* certificate = Child(reader, material, "certificate");
  if (certificate == nullptr) {
    return false;
  }
  std::optional<ByteVector> leaf =
      Bytes(reader, *certificate, "rawBytes", 1, kMaxCertificateBytes);
  if (!leaf) {
    return false;
  }
  bundle.certificate = *std::move(leaf);
  if (!ReadList(reader, material, "tlogEntries", kMaxSigstoreLogEntries,
                bundle.entries, ReadEntry)) {
    return false;
  }
  const base::JsonValue* times = Member(material, "timestampVerificationData");
  if (times == nullptr) {
    return true;
  }
  const Object* fields = AsObject(times);
  if (fields == nullptr) {
    reader.Fail("timestampVerificationData", "is not an object");
    return false;
  }
  return ReadList(reader, *fields, "rfc3161Timestamps", kMaxSigstoreTimestamps,
                  bundle.timestamps, ReadTimestamp);
}

bool ReadMessageSignature(Reader& reader, const Object& signature) {
  SigstoreBundle& bundle = reader.result.bundle;
  const Object* digest = Child(reader, signature, "messageDigest");
  std::optional<ByteVector> bytes =
      Bytes(reader, signature, "signature", 1, kMaxSignatureBytes);
  if (digest == nullptr || !bytes) {
    return false;
  }
  std::optional<std::string> algorithm =
      Text(reader, *digest, "algorithm", kMaxNameBytes);
  std::optional<ByteVector> value =
      Bytes(reader, *digest, "digest", 1, kMaxDigestBytes);
  if (!algorithm || !value) {
    return false;
  }
  bundle.signature = *std::move(bytes);
  bundle.digest_algorithm = *std::move(algorithm);
  bundle.digest = *std::move(value);
  return true;
}

bool IsKnownMediaType(std::string_view media_type) {
  return std::ranges::any_of(kMediaTypes, [media_type](std::string_view known) {
    return media_type == known;
  });
}

}

std::optional<ByteVector> DecodeBase64(std::string_view text) {
  while (text.ends_with('=')) {
    text.remove_suffix(1);
  }
  const bool plain = std::ranges::all_of(text, [](char value) {
    return absl::ascii_isalnum(static_cast<unsigned char>(value)) ||
           value == '+' || value == '/' || value == '-' || value == '_';
  });
  std::string decoded;
  if (!plain || (!absl::Base64Unescape(text, &decoded) &&
                 !absl::WebSafeBase64Unescape(text, &decoded))) {
    return std::nullopt;
  }
  return ByteVector(decoded.begin(), decoded.end());
}

SigstoreBundleRead ReadSigstoreBundle(std::string_view json) {
  Reader reader;
  if (json.size() > kMaxSigstoreBundleBytes) {
    reader.Fail("the file", "is larger than a signature may be");
    return std::move(reader.result);
  }
  const absl::StatusOr<base::JsonValue> document = base::ParseJson(
      json, base::JsonLimits{.max_nesting = 12, .max_entries = 1024});
  const Object* root = document.ok() ? AsObject(&*document) : nullptr;
  if (root == nullptr) {
    reader.Fail("the file", "is not a JSON object");
    return std::move(reader.result);
  }
  const std::string* media_type = AsString(Member(*root, "mediaType"));
  if (media_type == nullptr) {
    reader.Fail("mediaType", "is missing or is not a string");
    return std::move(reader.result);
  }
  const Object* material = AsObject(Member(*root, "verificationMaterial"));
  const Object* signature = AsObject(Member(*root, "messageSignature"));
  const bool keyless =
      material != nullptr && Member(*material, "certificate") != nullptr;
  if (!IsKnownMediaType(*media_type) || signature == nullptr || !keyless) {
    if (material == nullptr) {
      reader.Fail("verificationMaterial", "is missing or is not an object");
      return std::move(reader.result);
    }
    reader.result.form = SigstoreForm::kUnknown;
    reader.result.problem =
        absl::StrCat("the signature has the form ", *media_type,
                     ", or signs without a certificate or a message "
                     "signature, which this player does not evaluate");
    return std::move(reader.result);
  }
  if (ReadMaterial(reader, *material) &&
      ReadMessageSignature(reader, *signature)) {
    reader.result.form = SigstoreForm::kMessageSignature;
  }
  return std::move(reader.result);
}

}
