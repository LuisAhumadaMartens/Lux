#include "umbra/theme/trust_snapshot.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "umbra/base/json.h"
#include "umbra/theme/sigstore_bundle.h"

namespace umbra::theme {

namespace {

using Object = base::JsonValue::Object;

constexpr std::size_t kMaxAuthorities = 64;
constexpr std::size_t kMaxChainCertificates = 8;
constexpr std::size_t kMaxKeyBytes = 1024;
constexpr std::size_t kMaxCertificateBytes = 16384;
constexpr std::size_t kMaxTextBytes = 256;
constexpr std::size_t kMaxRefs = 8;

struct Reader {
  TrustSnapshot snapshot;
  std::string problem;

  bool Fail(std::string_view member, std::string_view what) {
    if (problem.empty()) {
      problem = absl::StrCat(member, " ", what);
    }
    return false;
  }
};

std::optional<int> Digits(std::string_view text, std::size_t offset,
                          std::size_t count) {
  int value = 0;
  for (const char digit : text.substr(offset, count)) {
    if (digit < '0' || digit > '9') {
      return std::nullopt;
    }
    value = (value * 10) + (digit - '0');
  }
  return value;
}

bool ReadPeriod(Reader& reader, const Object& object, std::string_view owner,
                ValidityPeriod& period) {
  const Object* fields = AsObject(Member(object, "validFor"));
  const std::string* start =
      fields == nullptr ? nullptr : AsString(Member(*fields, "start"));
  const std::optional<std::chrono::sys_seconds> first =
      start == nullptr ? std::nullopt : ReadTrustTime(*start);
  if (!first) {
    return reader.Fail(owner, "has no start of validity");
  }
  period.start = *first;
  const base::JsonValue* end = Member(*fields, "end");
  if (end == nullptr || std::holds_alternative<std::nullptr_t>(end->value)) {
    return true;
  }
  const std::string* text = AsString(end);
  const std::optional<std::chrono::sys_seconds> last =
      text == nullptr ? std::nullopt : ReadTrustTime(*text);
  if (!last || *last < period.start) {
    return reader.Fail(owner, "has an end of validity that cannot be read");
  }
  period.end = *last;
  return true;
}

std::optional<ByteVector> ReadBytes(const Object& object, std::string_view name,
                                    std::size_t maximum) {
  const std::string* text = AsString(Member(object, name));
  std::optional<ByteVector> bytes =
      text == nullptr ? std::nullopt : DecodeBase64(*text);
  if (!bytes || bytes->empty() || bytes->size() > maximum) {
    return std::nullopt;
  }
  return bytes;
}

bool ReadLog(Reader& reader, const Object& object, std::string_view owner,
             std::vector<TrustedLog>& logs) {
  TrustedLog log;
  const Object* key = AsObject(Member(object, "publicKey"));
  const Object* id = AsObject(Member(object, "logId"));
  if (key == nullptr || id == nullptr) {
    return reader.Fail(owner, "has an entry without a key or an identifier");
  }
  std::optional<ByteVector> bytes = ReadBytes(*key, "rawBytes", kMaxKeyBytes);
  std::optional<ByteVector> key_id = ReadBytes(*id, "keyId", kMaxKeyBytes);
  const std::string* details = AsString(Member(*key, "keyDetails"));
  if (!bytes || !key_id || details == nullptr ||
      details->size() > kMaxTextBytes) {
    return reader.Fail(owner, "has an entry whose key cannot be read");
  }
  if (!ReadPeriod(reader, *key, owner, log.valid)) {
    return false;
  }
  log.id = *std::move(key_id);
  log.public_key = *std::move(bytes);
  log.key_details = *details;
  logs.push_back(std::move(log));
  return true;
}

bool ReadAuthority(Reader& reader, const Object& object, std::string_view owner,
                   std::vector<TrustedAuthority>& authorities) {
  TrustedAuthority authority;
  const Object* chain = AsObject(Member(object, "certChain"));
  const base::JsonValue::Array* certificates =
      chain == nullptr ? nullptr : AsArray(Member(*chain, "certificates"));
  if (certificates == nullptr || certificates->empty() ||
      certificates->size() > kMaxChainCertificates) {
    return reader.Fail(owner, "has an entry without a certificate chain");
  }
  for (const base::JsonValue& item : *certificates) {
    const Object* fields = AsObject(&item);
    std::optional<ByteVector> bytes =
        fields == nullptr
            ? std::nullopt
            : ReadBytes(*fields, "rawBytes", kMaxCertificateBytes);
    if (!bytes) {
      return reader.Fail(owner, "has a certificate that cannot be read");
    }
    authority.chain.push_back(*std::move(bytes));
  }
  if (!ReadPeriod(reader, object, owner, authority.valid)) {
    return false;
  }
  authorities.push_back(std::move(authority));
  return true;
}

template <typename Item, typename Read>
bool ReadEach(Reader& reader, const Object& root, std::string_view name,
              bool required, std::vector<Item>& out, Read read) {
  const base::JsonValue* listed = Member(root, name);
  if (listed == nullptr && !required) {
    return true;
  }
  const base::JsonValue::Array* items = AsArray(listed);
  if (items == nullptr || items->size() > kMaxAuthorities) {
    return reader.Fail(name, "is missing, is not a list or is too long");
  }
  for (const base::JsonValue& item : *items) {
    const Object* fields = AsObject(&item);
    if (fields == nullptr || !read(reader, *fields, name, out)) {
      return reader.Fail(name, "holds a value that is not an object");
    }
  }
  return true;
}

bool ReadText(Reader& reader, const Object& object, std::string_view name,
              std::string& out) {
  const std::string* text = AsString(Member(object, name));
  if (text == nullptr || text->empty() || text->size() > kMaxTextBytes) {
    return reader.Fail(name, "is missing, empty or too long");
  }
  out = *text;
  return true;
}

bool ReadOfficial(Reader& reader, const Object& root) {
  const Object* fields = AsObject(Member(root, "officialIdentity"));
  if (fields == nullptr) {
    return reader.Fail("officialIdentity", "is missing or is not an object");
  }
  OfficialIdentity& official = reader.snapshot.official;
  if (!ReadText(reader, *fields, "issuer", official.issuer) ||
      !ReadText(reader, *fields, "workflow", official.workflow) ||
      !ReadText(reader, *fields, "repositoryId", official.repository_id) ||
      !ReadText(reader, *fields, "ownerId", official.owner_id) ||
      !ReadText(reader, *fields, "runnerEnvironment",
                official.runner_environment)) {
    return false;
  }
  const base::JsonValue::Array* refs = AsArray(Member(*fields, "themeRefs"));
  if (refs == nullptr || refs->empty() || refs->size() > kMaxRefs) {
    return reader.Fail("themeRefs", "is missing, empty or too long");
  }
  for (const base::JsonValue& item : *refs) {
    const std::string* ref = AsString(&item);
    if (ref == nullptr || ref->empty() || ref->size() > kMaxTextBytes) {
      return reader.Fail("themeRefs", "holds a value that is not a reference");
    }
    official.theme_refs.push_back(*ref);
  }
  return true;
}

bool ReadHeader(Reader& reader, const Object& root) {
  const std::string* media_type = AsString(Member(root, "mediaType"));
  if (media_type == nullptr || *media_type != kTrustSnapshotMediaType) {
    return reader.Fail("mediaType", "is not that of a trust snapshot");
  }
  const std::optional<std::int64_t> sequence =
      AsInteger(Member(root, "sequence"));
  if (!sequence || *sequence < 0) {
    return reader.Fail("sequence", "is not a whole number of zero or more");
  }
  const std::string* issued = AsString(Member(root, "issuedAt"));
  const std::optional<std::chrono::sys_seconds> time =
      issued == nullptr ? std::nullopt : ReadTrustTime(*issued);
  if (!time) {
    return reader.Fail("issuedAt", "is not a time");
  }
  const base::JsonValue::Array* revocations =
      AsArray(Member(root, "revocations"));
  if (revocations == nullptr || !revocations->empty()) {
    return reader.Fail("revocations",
                       "is missing or lists entries, which this player does "
                       "not yet apply");
  }
  reader.snapshot.sequence = *sequence;
  reader.snapshot.issued = *time;
  return true;
}

}

std::optional<std::chrono::sys_seconds> ReadTrustTime(std::string_view text) {
  if (text.size() < 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' ||
      text[13] != ':' || text[16] != ':' || text.back() != 'Z') {
    return std::nullopt;
  }
  const std::string_view fraction = text.substr(19, text.size() - 20);
  if (!fraction.empty() &&
      (fraction.size() < 2 || fraction.size() > 10 || fraction.front() != '.' ||
       !Digits(fraction, 1, fraction.size() - 1))) {
    return std::nullopt;
  }
  const std::optional<int> year = Digits(text, 0, 4);
  const std::optional<int> month = Digits(text, 5, 2);
  const std::optional<int> day = Digits(text, 8, 2);
  const std::optional<int> hour = Digits(text, 11, 2);
  const std::optional<int> minute = Digits(text, 14, 2);
  const std::optional<int> second = Digits(text, 17, 2);
  if (!year || !month || !day || !hour || !minute || !second || *hour > 23 ||
      *minute > 59 || *second > 59) {
    return std::nullopt;
  }
  const std::chrono::year_month_day date{
      std::chrono::year{*year},
      std::chrono::month{static_cast<unsigned>(*month)},
      std::chrono::day{static_cast<unsigned>(*day)}};
  if (!date.ok()) {
    return std::nullopt;
  }
  return std::chrono::sys_days{date} + std::chrono::hours{*hour} +
         std::chrono::minutes{*minute} + std::chrono::seconds{*second};
}

TrustSnapshotRead ReadTrustSnapshot(std::string_view json) {
  Reader reader;
  if (json.size() > kMaxTrustSnapshotBytes) {
    return {.snapshot = std::nullopt,
            .problem = "the trust snapshot is larger than one may be"};
  }
  const absl::StatusOr<base::JsonValue> document = base::ParseJson(
      json, base::JsonLimits{.max_nesting = 12, .max_entries = 4096});
  const Object* root = document.ok() ? AsObject(&*document) : nullptr;
  if (root == nullptr) {
    return {.snapshot = std::nullopt,
            .problem = "the trust snapshot is not a JSON object"};
  }
  const Object* trusted = AsObject(Member(*root, "trustedRoot"));
  if (trusted == nullptr) {
    reader.Fail("trustedRoot", "is missing or is not an object");
  }
  TrustSnapshot& snapshot = reader.snapshot;
  const bool read =
      trusted != nullptr && ReadHeader(reader, *root) &&
      ReadOfficial(reader, *root) &&
      ReadEach(reader, *trusted, "tlogs", true, snapshot.logs, ReadLog) &&
      ReadEach(reader, *trusted, "ctlogs", true, snapshot.certificate_logs,
               ReadLog) &&
      ReadEach(reader, *trusted, "certificateAuthorities", true,
               snapshot.certificate_authorities, ReadAuthority) &&
      ReadEach(reader, *trusted, "timestampAuthorities", false,
               snapshot.timestamp_authorities, ReadAuthority);
  if (!read) {
    return {.snapshot = std::nullopt, .problem = std::move(reader.problem)};
  }
  return {.snapshot = std::move(reader.snapshot), .problem = std::string()};
}

}
