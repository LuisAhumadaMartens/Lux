#include "sigstore_test_authority.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"

namespace umbra::theme::testing_support {

namespace {

struct KeyDeleter {
  void operator()(EVP_PKEY* key) const { EVP_PKEY_free(key); }
};
using Key = std::unique_ptr<EVP_PKEY, KeyDeleter>;

struct KeyContextDeleter {
  void operator()(EVP_PKEY_CTX* context) const { EVP_PKEY_CTX_free(context); }
};

struct ContextDeleter {
  void operator()(EVP_MD_CTX* context) const { EVP_MD_CTX_free(context); }
};

constexpr std::string_view kEcdsaSha256 = "\x2a\x86\x48\xce\x3d\x04\x03\x02";
constexpr std::string_view kEcdsaSha384 = "\x2a\x86\x48\xce\x3d\x04\x03\x03";
constexpr std::string_view kSha256 = "\x60\x86\x48\x01\x65\x03\x04\x02\x01";
constexpr std::string_view kSignedData = "\x2a\x86\x48\x86\xf7\x0d\x01\x07\x02";
constexpr std::string_view kTstInfo =
    "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x10\x01\x04";
constexpr std::string_view kContentType =
    "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x03";
constexpr std::string_view kMessageDigest =
    "\x2a\x86\x48\x86\xf7\x0d\x01\x09\x04";
constexpr std::string_view kOrganisation = "\x55\x04\x0a";
constexpr std::string_view kCommonName = "\x55\x04\x03";
constexpr std::string_view kBasicConstraints = "\x55\x1d\x13";
constexpr std::string_view kKeyUsage = "\x55\x1d\x0f";
constexpr std::string_view kExtendedKeyUsage = "\x55\x1d\x25";
constexpr std::string_view kSubjectAltName = "\x55\x1d\x11";
constexpr std::string_view kCodeSigning = "\x2b\x06\x01\x05\x05\x07\x03\x03";
constexpr std::string_view kTimeStamping = "\x2b\x06\x01\x05\x05\x07\x03\x08";
constexpr std::string_view kTimestampList =
    "\x2b\x06\x01\x04\x01\xd6\x79\x02\x04\x02";
constexpr std::string_view kFulcioPrefix =
    "\x2b\x06\x01\x04\x01\x83\xbf\x30\x01";
constexpr std::string_view kPolicy = "\x2b\x06\x01\x04\x01\x83\xbf\x30\x02";

Key Generate(const char* type, const char* curve) {
  const std::unique_ptr<EVP_PKEY_CTX, KeyContextDeleter> context(
      EVP_PKEY_CTX_new_from_name(nullptr, type, nullptr));
  EVP_PKEY* key = nullptr;
  if (context == nullptr || EVP_PKEY_keygen_init(context.get()) <= 0 ||
      (curve != nullptr &&
       EVP_PKEY_CTX_set_group_name(context.get(), curve) <= 0) ||
      EVP_PKEY_generate(context.get(), &key) <= 0) {
    return {};
  }
  return Key(key);
}

std::string PublicKey(const Key& key) {
  unsigned char* encoded = nullptr;
  const int size = i2d_PUBKEY(key.get(), &encoded);
  if (size <= 0) {
    return {};
  }
  std::string result(reinterpret_cast<const char*>(encoded),
                     static_cast<std::size_t>(size));
  OPENSSL_free(encoded);
  return result;
}

std::string SignWith(const Key& key, const EVP_MD* digest,
                     std::string_view message) {
  const std::unique_ptr<EVP_MD_CTX, ContextDeleter> context(EVP_MD_CTX_new());
  std::size_t size = 0;
  const auto* data = reinterpret_cast<const unsigned char*>(message.data());
  if (context == nullptr ||
      EVP_DigestSignInit(context.get(), nullptr, digest, nullptr, key.get()) !=
          1 ||
      EVP_DigestSign(context.get(), nullptr, &size, data, message.size()) !=
          1) {
    return {};
  }
  std::string signature(size, '\0');
  if (EVP_DigestSign(context.get(),
                     reinterpret_cast<unsigned char*>(signature.data()), &size,
                     data, message.size()) != 1) {
    return {};
  }
  signature.resize(size);
  return signature;
}

std::string Sha256(std::string_view data) {
  std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
  unsigned int size = 0;
  EVP_Digest(data.data(), data.size(), digest.data(), &size, EVP_sha256(),
             nullptr);
  return {reinterpret_cast<const char*>(digest.data()), size};
}

std::string Tlv(std::uint8_t tag, std::string_view content) {
  std::string out(1, static_cast<char>(tag));
  if (content.size() < 128) {
    out.push_back(static_cast<char>(content.size()));
  } else {
    std::string digits;
    for (std::size_t rest = content.size(); rest != 0; rest >>= 8U) {
      digits.insert(digits.begin(), static_cast<char>(rest & 0xffU));
    }
    out.push_back(static_cast<char>(0x80U | digits.size()));
    out.append(digits);
  }
  out.append(content);
  return out;
}

std::string Join(std::initializer_list<std::string_view> parts) {
  std::string out;
  for (const std::string_view part : parts) {
    out.append(part);
  }
  return out;
}

std::string Seq(std::initializer_list<std::string_view> parts) {
  return Tlv(0x30, Join(parts));
}

std::string Set(std::initializer_list<std::string_view> parts) {
  return Tlv(0x31, Join(parts));
}

std::string Oid(std::string_view encoded) { return Tlv(0x06, encoded); }

std::string Int(std::uint64_t value) {
  std::string digits;
  do {
    digits.insert(digits.begin(), static_cast<char>(value & 0xffU));
    value >>= 8U;
  } while (value != 0);
  if ((static_cast<unsigned char>(digits.front()) & 0x80U) != 0) {
    digits.insert(digits.begin(), '\0');
  }
  return Tlv(0x02, digits);
}

std::string Octets(std::string_view content) { return Tlv(0x04, content); }

std::string BitString(std::string_view content) {
  return Tlv(0x03, absl::StrCat(std::string_view("\0", 1), content));
}

std::string TimeText(std::chrono::sys_seconds time, bool four_digit_year) {
  const std::chrono::sys_days day =
      std::chrono::floor<std::chrono::sys_days::duration>(time);
  const std::chrono::year_month_day date(day);
  const std::chrono::hh_mm_ss clock(time - day);
  const int year = static_cast<int>(date.year());
  return absl::StrCat(
      four_digit_year ? absl::Dec(year, absl::kZeroPad4)
                      : absl::Dec(year % 100, absl::kZeroPad2),
      absl::Dec(static_cast<unsigned>(date.month()), absl::kZeroPad2),
      absl::Dec(static_cast<unsigned>(date.day()), absl::kZeroPad2),
      absl::Dec(clock.hours().count(), absl::kZeroPad2),
      absl::Dec(clock.minutes().count(), absl::kZeroPad2),
      absl::Dec(clock.seconds().count(), absl::kZeroPad2), "Z");
}

std::string Name(std::string_view organisation, std::string_view common_name) {
  return Seq({Set({Seq({Oid(kOrganisation), Tlv(0x13, organisation)})}),
              Set({Seq({Oid(kCommonName), Tlv(0x13, common_name)})})});
}

std::string Extension(std::string_view oid, bool critical,
                      std::string_view value) {
  return Seq({Oid(oid), critical ? std::string("\x01\x01\xff", 3) : "",
              Octets(value)});
}

std::string Algorithm(std::string_view oid) { return Seq({Oid(oid)}); }

struct CertificateRequest {
  std::uint64_t serial = 1;
  std::string issuer;
  std::string subject;
  std::chrono::sys_seconds not_before;
  std::chrono::sys_seconds not_after;
  std::string public_key;
  std::string extensions;
};

std::string Body(const CertificateRequest& request) {
  return Seq({Tlv(0xa0, Int(2)), Int(request.serial), Algorithm(kEcdsaSha384),
              request.issuer,
              Seq({Tlv(0x17, TimeText(request.not_before, false)),
                   Tlv(0x17, TimeText(request.not_after, false))}),
              request.subject, request.public_key,
              Tlv(0xa3, Tlv(0x30, request.extensions))});
}

std::string Issue(const CertificateRequest& request, const Key& issuer_key) {
  const std::string body = Body(request);
  return Seq({body, Algorithm(kEcdsaSha384),
              BitString(SignWith(issuer_key, EVP_sha384(), body))});
}

std::string Big(std::uint64_t value, std::size_t bytes) {
  std::string out;
  while (bytes != 0) {
    out.push_back(static_cast<char>((value >> (8U * --bytes)) & 0xffU));
  }
  return out;
}

std::string Pem(std::string_view der) {
  const std::string encoded = absl::Base64Escape(der);
  std::string pem = "-----BEGIN CERTIFICATE-----\n";
  for (std::size_t offset = 0; offset < encoded.size(); offset += 64) {
    pem.append(encoded.substr(offset, 64));
    pem.push_back('\n');
  }
  pem.append("-----END CERTIFICATE-----\n");
  return pem;
}

std::string NodeHash(std::string_view left, std::string_view right) {
  return Sha256(absl::StrCat(std::string_view("\x01", 1), left, right));
}

std::size_t SplitPoint(std::size_t count) {
  std::size_t split = 1;
  while (split * 2 < count) {
    split *= 2;
  }
  return split;
}

std::string TreeRoot(const std::vector<std::string>& leaves, std::size_t first,
                     std::size_t count) {
  if (count == 1) {
    return leaves[first];
  }
  const std::size_t split = SplitPoint(count);
  return NodeHash(TreeRoot(leaves, first, split),
                  TreeRoot(leaves, first + split, count - split));
}

void TreePath(const std::vector<std::string>& leaves, std::size_t first,
              std::size_t count, std::size_t index,
              std::vector<std::string>& path) {
  if (count == 1) {
    return;
  }
  const std::size_t split = SplitPoint(count);
  if (index < split) {
    TreePath(leaves, first, split, index, path);
    path.push_back(TreeRoot(leaves, first + split, count - split));
  } else {
    TreePath(leaves, first + split, count - split, index - split, path);
    path.push_back(TreeRoot(leaves, first, split));
  }
}

void Flip(std::string& bytes) {
  bytes[bytes.size() / 2] = static_cast<char>(bytes[bytes.size() / 2] ^ 0x01);
}

std::string Quote(std::string_view text) {
  return absl::StrCat("\"", text, "\"");
}

std::string Encoded(std::string_view bytes) {
  return Quote(absl::Base64Escape(bytes));
}

std::string ValidFrom(std::string_view start) {
  return absl::StrCat(R"({"start":")", start, "\"}");
}

constexpr std::string_view kStart = "2026-01-01T00:00:00Z";

std::string LogJson(std::string_view url, std::string_view public_key,
                    std::string_view details) {
  return absl::StrCat("{\"baseUrl\":", Quote(url),
                      ",\"hashAlgorithm\":\"SHA2_256\",\"publicKey\":{"
                      "\"rawBytes\":",
                      Encoded(public_key), ",\"keyDetails\":", Quote(details),
                      ",\"validFor\":", ValidFrom(kStart),
                      R"(},"logId":{"keyId":)", Encoded(Sha256(public_key)),
                      "}}");
}

std::string AuthorityJson(std::string_view url,
                          std::initializer_list<std::string_view> chain) {
  std::string certificates;
  for (const std::string_view certificate : chain) {
    absl::StrAppend(&certificates, certificates.empty() ? "" : ",",
                    "{\"rawBytes\":", Encoded(certificate), "}");
  }
  return absl::StrCat("{\"uri\":", Quote(url),
                      R"(,"certChain":{"certificates":[)", certificates,
                      "]},\"validFor\":", ValidFrom(kStart), "}");
}

}

struct SigstoreTestAuthority::Keys {
  Key root = Generate("EC", "P-384");
  Key intermediate = Generate("EC", "P-384");
  Key certificate_log = Generate("EC", "P-256");
  Key first_log = Generate("EC", "P-256");
  Key second_log = Generate("ED25519", nullptr);
  Key time_root = Generate("EC", "P-384");
  Key time_leaf = Generate("EC", "P-384");
  std::string root_certificate;
  std::string intermediate_certificate;
  std::string time_root_certificate;
  std::string time_leaf_certificate;
  std::string intermediate_name;
  std::string time_root_name;
};

SigstoreTestAuthority::SigstoreTestAuthority(std::string_view organisation)
    : keys_(std::make_unique<Keys>()) {
  keys_->intermediate_name = Name(organisation, "test-intermediate");
  keys_->time_root_name = Name(organisation, "test-time-root");
  using std::chrono::seconds;
  using std::chrono::sys_seconds;
  const sys_seconds from{seconds{1767225600}};
  const sys_seconds until{seconds{1893456000}};
  const std::string authority =
      Extension(kBasicConstraints, true, Seq({std::string("\x01\x01\xff", 3)}));
  const std::string root_name = Name(organisation, "test-root");
  keys_->root_certificate = Issue({.serial = 1,
                                   .issuer = root_name,
                                   .subject = root_name,
                                   .not_before = from,
                                   .not_after = until,
                                   .public_key = PublicKey(keys_->root),
                                   .extensions = authority},
                                  keys_->root);
  keys_->intermediate_certificate =
      Issue({.serial = 2,
             .issuer = root_name,
             .subject = keys_->intermediate_name,
             .not_before = from,
             .not_after = until,
             .public_key = PublicKey(keys_->intermediate),
             .extensions = authority},
            keys_->root);
  keys_->time_root_certificate =
      Issue({.serial = 3,
             .issuer = keys_->time_root_name,
             .subject = keys_->time_root_name,
             .not_before = from,
             .not_after = until,
             .public_key = PublicKey(keys_->time_root),
             .extensions = authority},
            keys_->time_root);
  keys_->time_leaf_certificate =
      Issue({.serial = 4,
             .issuer = keys_->time_root_name,
             .subject = Name(organisation, "test-time"),
             .not_before = from,
             .not_after = until,
             .public_key = PublicKey(keys_->time_leaf),
             .extensions =
                 Extension(kExtendedKeyUsage, true, Seq({Oid(kTimeStamping)}))},
            keys_->time_root);
}

SigstoreTestAuthority::~SigstoreTestAuthority() = default;

SignRequest SigstoreTestAuthority::Official(std::string_view tag) {
  SignRequest request;
  request.owner_id = "2002";
  request.owner_uri = "https://github.com/lux-official";
  request.repository_id = "1001";
  request.ref = absl::StrCat("refs/tags/", tag);
  request.workflow_uri = absl::StrCat(
      "https://github.com/lux-official/lux/.github/workflows/"
      "release-themes.yml@",
      request.ref);
  return request;
}

SignRequest SigstoreTestAuthority::Person(std::string_view email) {
  SignRequest request;
  request.issuer = "https://accounts.example.test";
  request.owner_id.clear();
  request.owner_uri.clear();
  request.repository_id.clear();
  request.workflow_uri.clear();
  request.ref.clear();
  request.runner.clear();
  request.email = std::string(email);
  return request;
}

std::string SigstoreTestAuthority::TrustSnapshot(
    std::int64_t sequence, std::string_view issued_at) const {
  return absl::StrCat(
      "{\"mediaType\":\"application/vnd.cat.lux.trust-snapshot.v1+json\","
      "\"sequence\":",
      sequence, ",\"issuedAt\":", Quote(issued_at),
      ",\"officialIdentity\":{\"issuer\":"
      "\"https://token.actions.githubusercontent.com\",\"workflow\":"
      "\".github/workflows/release-themes.yml\",\"repositoryId\":\"1001\","
      "\"ownerId\":\"2002\",\"runnerEnvironment\":\"github-hosted\","
      "\"themeRefs\":[\"refs/tags/v*\"]},\"revocations\":[],"
      "\"trustedRoot\":{\"mediaType\":"
      "\"application/vnd.dev.sigstore.trustedroot+json;version=0.1\","
      "\"tlogs\":[",
      LogJson("https://log1.lux.test", PublicKey(keys_->first_log),
              "PKIX_ECDSA_P256_SHA_256"),
      ",",
      LogJson("https://log2.lux.test", PublicKey(keys_->second_log),
              "PKIX_ED25519"),
      "],\"ctlogs\":[",
      LogJson("https://ct.lux.test", PublicKey(keys_->certificate_log),
              "PKIX_ECDSA_P256_SHA_256"),
      "],\"certificateAuthorities\":[",
      AuthorityJson("https://ca.lux.test",
                    {keys_->intermediate_certificate, keys_->root_certificate}),
      "],\"timestampAuthorities\":[",
      AuthorityJson("https://time.lux.test", {keys_->time_leaf_certificate,
                                              keys_->time_root_certificate}),
      "]}}");
}

namespace {

std::string FulcioExtension(char id, std::string_view value) {
  return Extension(absl::StrCat(kFulcioPrefix, std::string_view(&id, 1)), false,
                   Tlv(0x0c, value));
}

std::string LeafExtensions(const SignRequest& request) {
  std::string extensions =
      Extension(kKeyUsage, true, std::string("\x03\x02\x07\x80", 4));
  if (request.code_signing) {
    extensions.append(
        Extension(kExtendedKeyUsage, false, Seq({Oid(kCodeSigning)})));
  }
  extensions.append(
      Extension(kSubjectAltName, true,
                Seq({request.email.empty() ? Tlv(0x86, request.workflow_uri)
                                           : Tlv(0x81, request.email)})));
  extensions.append(FulcioExtension(8, request.issuer));
  if (!request.email.empty()) {
    return extensions;
  }
  extensions.append(FulcioExtension(9, request.workflow_uri));
  extensions.append(FulcioExtension(11, request.runner));
  extensions.append(FulcioExtension(14, request.ref));
  extensions.append(FulcioExtension(15, request.repository_id));
  extensions.append(FulcioExtension(16, request.owner_uri));
  extensions.append(FulcioExtension(17, request.owner_id));
  extensions.append(FulcioExtension(18, request.workflow_uri));
  return extensions;
}

std::string CertificateTimestamp(const Key& log, std::string_view issuer_key,
                                 std::string_view body,
                                 const SignRequest& request) {
  const std::string extensions = request.timestamp_extensions
                                     ? std::string("\x00\x00\x02\x01\x02", 5)
                                     : std::string();
  const auto millis = static_cast<std::uint64_t>(
      std::chrono::milliseconds(request.signed_at.time_since_epoch()).count());
  const std::string input =
      absl::StrCat(std::string_view("\0\0", 2), Big(millis, 8), Big(1, 2),
                   Sha256(issuer_key), Big(body.size(), 3), body,
                   Big(extensions.size(), 2), extensions);
  std::string signature = SignWith(log, EVP_sha256(), input);
  if (request.tamper == Tamper::kCertificateTimestamp) {
    Flip(signature);
  }
  const std::string timestamp = absl::StrCat(
      std::string_view("\0", 1), Sha256(PublicKey(log)), Big(millis, 8),
      Big(extensions.size(), 2), extensions, std::string_view("\x04\x03", 2),
      Big(signature.size(), 2), signature);
  const std::string list = absl::StrCat(Big(timestamp.size(), 2), timestamp);
  return Octets(absl::StrCat(Big(list.size(), 2), list));
}

std::string TimestampToken(const Key& key, std::string_view certificates,
                           std::string_view issuer_name,
                           std::string_view signature,
                           const SignRequest& request) {
  std::string imprint = Sha256(signature);
  if (request.tamper == Tamper::kTimestampImprint) {
    Flip(imprint);
  }
  const std::string info = Seq(
      {Int(1), Oid(kPolicy),
       Seq({Seq({Oid(kSha256), std::string("\x05\x00", 2)}), Octets(imprint)}),
       Int(77),
       Tlv(0x18,
           TimeText(request.signed_at + request.timestamp_offset, true))});
  const std::string attributes =
      Join({Seq({Oid(kContentType), Set({Oid(kTstInfo)})}),
            Seq({Oid(kMessageDigest), Set({Octets(Sha256(info))})})});
  const std::string signed_attributes = Tlv(0x31, attributes);
  std::string token_signature = SignWith(key, EVP_sha256(), signed_attributes);
  if (request.tamper == Tamper::kTimestamp) {
    Flip(token_signature);
  }
  const std::string signer =
      Seq({Int(1), Seq({issuer_name, Int(4)}), Algorithm(kSha256),
           Tlv(0xa0, attributes), Algorithm(kEcdsaSha256),
           Octets(token_signature)});
  const std::string data = Seq({Int(3), Set({Algorithm(kSha256)}),
                                Seq({Oid(kTstInfo), Tlv(0xa0, Octets(info))}),
                                Tlv(0xa0, certificates), Set({signer})});
  return Seq({Seq({Int(0)}), Seq({Oid(kSignedData), Tlv(0xa0, data)})});
}

struct LogKey {
  const Key* key;
  const EVP_MD* digest;
  std::string origin;
  std::string name;
};

std::string EntryBody(const SignRequest& request, std::string_view digest,
                      std::string_view signature,
                      std::string_view certificate) {
  if (request.log_version == 1) {
    return absl::StrCat(
        "{\"apiVersion\":\"0.0.1\",\"kind\":\"hashedrekord\",\"spec\":{"
        "\"data\":{\"hash\":{\"algorithm\":\"sha256\",\"value\":\"",
        absl::BytesToHexString(digest), R"("}},"signature":{"content":)",
        Encoded(signature), R"(,"publicKey":{"content":)",
        Encoded(Pem(certificate)), "}}}}");
  }
  return absl::StrCat(
      "{\"apiVersion\":\"0.0.2\",\"kind\":\"hashedrekord\",\"spec\":{"
      "\"hashedRekordV002\":{\"data\":{\"algorithm\":\"SHA2_256\","
      "\"digest\":",
      Encoded(digest), R"(},"signature":{"content":)", Encoded(signature),
      ",\"verifier\":{\"keyDetails\":\"PKIX_ECDSA_P256_SHA_256\","
      "\"x509Certificate\":{\"rawBytes\":",
      Encoded(certificate), "}}}}}}");
}

std::string LogEntry(const LogKey& log, std::string body,
                     const SignRequest& request) {
  constexpr std::size_t kIndex = 2;
  constexpr std::int64_t kGlobalIndex = 9000;
  std::vector<std::string> leaves;
  for (const std::string_view other :
       {"first", "second", "", "fourth", "fifth"}) {
    leaves.push_back(Sha256(
        absl::StrCat(std::string_view("\0", 1), other.empty() ? body : other)));
  }
  std::vector<std::string> path;
  TreePath(leaves, 0, leaves.size(), kIndex, path);
  const std::string root = TreeRoot(leaves, 0, leaves.size());
  if (request.tamper == Tamper::kProofHash) {
    Flip(path.front());
  }
  const std::string note = absl::StrCat(log.origin, "\n", leaves.size(), "\n",
                                        absl::Base64Escape(root), "\n");
  std::string checkpoint_signature = SignWith(*log.key, log.digest, note);
  if (request.tamper == Tamper::kCheckpointSignature) {
    Flip(checkpoint_signature);
  }
  const std::string log_id = Sha256(PublicKey(*log.key));
  const std::string envelope =
      absl::StrCat(note, "\n\xe2\x80\x94 ", log.name, " ",
                   absl::Base64Escape(
                       absl::StrCat(log_id.substr(0, 4), checkpoint_signature)),
                   "\n");
  const std::int64_t integrated =
      request.signed_at.time_since_epoch().count() + 5;
  std::string promise;
  if (request.log_version == 1 && request.entry_timestamp) {
    std::string entry_signature =
        SignWith(*log.key, log.digest,
                 absl::StrCat(R"({"body":")", absl::Base64Escape(body),
                              R"(","integratedTime":)", integrated,
                              R"(,"logID":")", absl::BytesToHexString(log_id),
                              R"(","logIndex":)", kGlobalIndex, "}"));
    if (request.tamper == Tamper::kEntryTimestamp) {
      Flip(entry_signature);
    }
    promise = absl::StrCat(R"(,"inclusionPromise":{"signedEntryTimestamp":)",
                           Encoded(entry_signature), "}");
  }
  if (request.tamper == Tamper::kLogBody) {
    body = absl::StrReplaceAll(body, {{"hashedrekord", "hashedrekorb"}});
  }
  std::string hashes;
  for (const std::string& hash : path) {
    absl::StrAppend(&hashes, hashes.empty() ? "" : ",", Encoded(hash));
  }
  std::string escaped;
  for (const char value : envelope) {
    escaped.append(value == '\n' ? "\\n" : std::string(1, value));
  }
  return absl::StrCat(
      R"({"logIndex":")", kGlobalIndex, R"(","logId":{"keyId":)",
      Encoded(log_id),
      "},\"kindVersion\":{\"kind\":\"hashedrekord\","
      "\"version\":\"0.0.",
      request.log_version, "\"}",
      request.log_version == 1
          ? absl::StrCat(R"(,"integratedTime":")", integrated, "\"")
          : std::string(),
      promise, R"(,"inclusionProof":{"logIndex":")", kIndex, R"(","rootHash":)",
      Encoded(root), R"(,"treeSize":")", leaves.size(), R"(","hashes":[)",
      hashes, R"(],"checkpoint":{"envelope":")", escaped,
      R"("}},"canonicalizedBody":)", Encoded(body), "}");
}

}

std::string SigstoreTestAuthority::Sign(std::string_view bundle,
                                        const SignRequest& request) const {
  const Key signer = Generate("EC", "P-256");
  CertificateRequest leaf{
      .serial = 4096,
      .issuer = keys_->intermediate_name,
      .subject = Tlv(0x30, ""),
      .not_before = request.signed_at,
      .not_after = request.signed_at + std::chrono::minutes(10),
      .public_key = PublicKey(signer),
      .extensions = LeafExtensions(request)};
  leaf.extensions.append(
      Extension(kTimestampList, false,
                CertificateTimestamp(keys_->certificate_log,
                                     PublicKey(keys_->intermediate), Body(leaf),
                                     request)));
  const std::string certificate = Issue(leaf, keys_->intermediate);
  const std::string digest = Sha256(bundle);
  std::string signature = SignWith(signer, EVP_sha256(), bundle);
  if (request.tamper == Tamper::kSignature) {
    Flip(signature);
  }
  const LogKey log =
      request.log_version == 1
          ? LogKey{.key = &keys_->first_log,
                   .digest = EVP_sha256(),
                   .origin = "log1.lux.test - 4611686018427387904",
                   .name = "log1.lux.test"}
          : LogKey{.key = &keys_->second_log,
                   .digest = nullptr,
                   .origin = "log2.lux.test",
                   .name = "log2.lux.test"};
  const std::string entry = LogEntry(
      log, EntryBody(request, digest, signature, certificate), request);
  std::string timestamps;
  if (request.timestamp) {
    std::string certificates;
    if (request.embed_timestamp_certificates) {
      certificates = request.reverse_timestamp_certificates
                         ? absl::StrCat(keys_->time_root_certificate,
                                        keys_->time_leaf_certificate)
                         : absl::StrCat(keys_->time_leaf_certificate,
                                        keys_->time_root_certificate);
    }
    timestamps = absl::StrCat(
        ",\"timestampVerificationData\":{\"rfc3161Timestamps\":["
        "{\"signedTimestamp\":",
        Encoded(TimestampToken(keys_->time_leaf, certificates,
                               keys_->time_root_name, signature, request)),
        "}]}");
  }
  return absl::StrCat(
      "{\"mediaType\":", Quote(request.media_type),
      R"(,"verificationMaterial":{"certificate":{"rawBytes":)",
      Encoded(certificate), "},\"tlogEntries\":[", entry, "]", timestamps,
      "},\"messageSignature\":{\"messageDigest\":{\"algorithm\":\"SHA2_256\","
      "\"digest\":",
      Encoded(digest), "},\"signature\":", Encoded(signature), "}}");
}

}
