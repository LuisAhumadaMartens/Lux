#include "umbra/base/x509_certificate.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "umbra/base/byte_reader.h"
#include "umbra/base/der_reader.h"

namespace umbra::base {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::uint8_t kSequence = 0x30;
constexpr std::uint8_t kOid = 0x06;
constexpr std::uint8_t kOctetString = 0x04;
constexpr std::size_t kMaxExtensions = 64;
constexpr std::size_t kMaxSubjectNames = 128;
constexpr std::size_t kMaxScts = 32;
constexpr std::array<std::uint8_t, 9> kFulcioOidPrefix{
    0x2b, 0x06, 0x01, 0x04, 0x01, 0x83, 0xbf, 0x30, 0x01};
constexpr std::array<std::uint8_t, 3> kSubjectAltNameOid{0x55, 0x1d, 0x11};
constexpr std::array<std::uint8_t, 10> kSctOid{0x2b, 0x06, 0x01, 0x04, 0x01,
                                               0xd6, 0x79, 0x02, 0x04, 0x02};

std::optional<DerElement> Only(Bytes data, std::uint8_t tag) {
  DerReader reader(data);
  auto element = reader.Read(tag);
  return reader.empty() ? element : std::nullopt;
}

bool IsAlgorithm(const DerElement& element) {
  DerReader fields(element.value);
  return fields.Read(kOid) &&
         (fields.empty() || (fields.Read().has_value() && fields.empty()));
}

bool IsName(const DerElement& name) {
  DerReader rdns(name.value);
  while (!rdns.empty()) {
    const auto rdn = rdns.Read(0x31);
    if (!rdn || rdn->value.empty()) {
      return false;
    }
    DerReader members(rdn->value);
    while (!members.empty()) {
      const auto member = members.Read(kSequence);
      if (!member) {
        return false;
      }
      DerReader attribute(member->value);
      if (!attribute.Read(kOid) || !attribute.Read() || !attribute.empty()) {
        return false;
      }
    }
  }
  return true;
}

bool IsPublicKeyInfo(const DerElement& spki) {
  DerReader fields(spki.value);
  const auto algorithm = fields.Read(kSequence);
  const auto key = fields.Read(0x03);
  return algorithm && IsAlgorithm(*algorithm) && key && key->value.size() > 1 &&
         fields.empty();
}

std::optional<std::chrono::sys_seconds> ParseCertificateTime(
    const DerElement& time) {
  if (time.tag == 0x17) {
    return ReadDerTime(time);
  }
  if (time.tag != 0x18 || time.value.size() != 15) {
    return std::nullopt;
  }
  const auto parsed = ReadDerTime(time);
  constexpr auto kFirstGeneralizedTime =
      std::chrono::sys_days{std::chrono::year{2050} / std::chrono::January / 1};
  if (!parsed || *parsed < kFirstGeneralizedTime) {
    return std::nullopt;
  }
  return parsed;
}

bool ReadValidity(Bytes value, X509Certificate& certificate) {
  DerReader fields(value);
  const auto first = fields.Read();
  const auto last = fields.Read();
  if (!first || !last || !fields.empty()) {
    return false;
  }
  const auto start = ParseCertificateTime(*first);
  const auto end = ParseCertificateTime(*last);
  if (!start || !end || *start > *end) {
    return false;
  }
  certificate.not_before = *start;
  certificate.not_after = *end;
  return true;
}

bool Printable(Bytes value) {
  return !value.empty() && std::ranges::none_of(value, [](std::uint8_t byte) {
    return byte < 0x20 || byte == 0x7f;
  });
}

std::string_view AsText(Bytes data) {
  return {reinterpret_cast<const char*>(data.data()), data.size()};
}

bool ReadFulcio(std::uint8_t id, Bytes value, FulcioIdentity& identity) {
  if (id == 0 || id == 7 || id > 24) {
    return true;
  }
  if (id >= 8) {
    const auto text = Only(value, 0x0c);
    if (!text) {
      return false;
    }
    value = text->value;
  }
  if (value.empty()) {
    return id == 15 || id == 16 || id == 17 || id == 22 || id == 23;
  }
  if (!Printable(value) || (id < 8 && !IsDerUtf8String(value))) {
    return false;
  }
  constexpr std::array<std::string_view FulcioIdentity::*, 25> kFields{
      nullptr,
      &FulcioIdentity::issuer,
      &FulcioIdentity::workflow_trigger,
      &FulcioIdentity::workflow_sha,
      &FulcioIdentity::workflow_name,
      &FulcioIdentity::workflow_repository,
      &FulcioIdentity::workflow_ref,
      nullptr,
      &FulcioIdentity::issuer,
      &FulcioIdentity::build_signer_uri,
      &FulcioIdentity::build_signer_digest,
      &FulcioIdentity::runner_environment,
      &FulcioIdentity::repository_uri,
      &FulcioIdentity::repository_digest,
      &FulcioIdentity::repository_ref,
      &FulcioIdentity::repository_id,
      &FulcioIdentity::owner_uri,
      &FulcioIdentity::owner_id,
      &FulcioIdentity::build_config_uri,
      &FulcioIdentity::build_config_digest,
      &FulcioIdentity::build_trigger,
      &FulcioIdentity::run_invocation_uri,
      &FulcioIdentity::repository_visibility,
      &FulcioIdentity::deployment_environment,
      &FulcioIdentity::token_subject};
  auto& field = identity.*kFields.at(id);
  const auto text = AsText(value);
  if (!field.empty() && field != text) {
    return false;
  }
  field = text;
  return true;
}

bool IsFulcioOid(Bytes oid) {
  return oid.size() == kFulcioOidPrefix.size() + 1 &&
         std::ranges::equal(oid.first(kFulcioOidPrefix.size()),
                            kFulcioOidPrefix);
}

bool ReadOtherName(Bytes value, X509Certificate& certificate) {
  DerReader fields(value);
  const auto oid = fields.Read(kOid);
  const auto wrapped = fields.Read(0xa0);
  if (!oid || !wrapped || !fields.empty()) {
    return false;
  }
  DerReader inner(wrapped->value);
  const auto item = inner.Read();
  if (!item || !inner.empty()) {
    return false;
  }
  if (IsFulcioOid(oid->value) && oid->value.back() == 7) {
    if (item->tag != 0x0c || !Printable(item->value)) {
      return false;
    }
    certificate.fulcio_other_names.push_back(AsText(item->value));
  }
  return true;
}

bool ReadSubjectAltNames(Bytes value, X509Certificate& certificate) {
  const auto sequence = Only(value, kSequence);
  if (!sequence || sequence->value.empty() || !ValidateDer(value)) {
    return false;
  }
  DerReader names(sequence->value);
  std::size_t count = 0;
  while (!names.empty()) {
    const auto name = names.Read();
    if (!name || ++count > kMaxSubjectNames || name->value.empty()) {
      return false;
    }
    switch (name->tag) {
      case 0x81:
      case 0x82:
      case 0x86:
        if (!Printable(name->value) ||
            !std::ranges::all_of(
                name->value, [](std::uint8_t byte) { return byte < 128; })) {
          return false;
        }
        if (name->tag == 0x81) {
          certificate.email_names.push_back(AsText(name->value));
        } else if (name->tag == 0x86) {
          certificate.uri_names.push_back(AsText(name->value));
        }
        break;
      case 0x87:
        if (name->value.size() != 4 && name->value.size() != 16) {
          return false;
        }
        break;
      case 0xa0:
        if (!ReadOtherName(name->value, certificate)) {
          return false;
        }
        break;
      case 0xa3:
      case 0xa4:
      case 0xa5:
      case 0x88:
        break;
      default:
        return false;
    }
  }
  return true;
}

std::optional<Bytes> ReadTlsVector(ByteReader& reader) {
  const auto length = reader.ReadU16();
  if (!length.ok()) {
    return std::nullopt;
  }
  const auto bytes = reader.ReadBytes(*length);
  return bytes.ok() ? std::optional(*bytes) : std::nullopt;
}

std::optional<SignedCertificateTimestamp> ParseSct(Bytes bytes) {
  ByteReader reader(bytes);
  const auto version = reader.ReadU8();
  const auto log_id = reader.ReadBytes(32);
  const auto timestamp = reader.ReadU64();
  const auto extensions = ReadTlsVector(reader);
  const auto hash = reader.ReadU8();
  const auto algorithm = reader.ReadU8();
  const auto signature = ReadTlsVector(reader);
  if (!version.ok() || *version != 0 || !log_id.ok() || !timestamp.ok() ||
      !extensions || !hash.ok() || !algorithm.ok() || !signature ||
      signature->empty() || reader.remaining() != 0) {
    return std::nullopt;
  }
  return SignedCertificateTimestamp{.log_id = *log_id,
                                    .timestamp_ms = *timestamp,
                                    .extensions = *extensions,
                                    .hash_algorithm = *hash,
                                    .signature_algorithm = *algorithm,
                                    .signature = *signature};
}

bool ReadScts(Bytes value, X509Certificate& certificate) {
  const auto octets = Only(value, kOctetString);
  if (!octets) {
    return false;
  }
  ByteReader outer(octets->value);
  const auto list_bytes = ReadTlsVector(outer);
  if (!list_bytes || list_bytes->empty() || outer.remaining() != 0) {
    return false;
  }
  ByteReader list(*list_bytes);
  while (list.remaining() != 0) {
    const auto entry = ReadTlsVector(list);
    if (!entry ||
        certificate.signed_certificate_timestamps.size() >= kMaxScts) {
      return false;
    }
    const auto sct = ParseSct(*entry);
    if (!sct) {
      return false;
    }
    certificate.signed_certificate_timestamps.push_back(*sct);
  }
  return true;
}

bool DecodeExtension(const X509Extension& extension,
                     X509Certificate& certificate) {
  if (std::ranges::equal(extension.oid, kSubjectAltNameOid)) {
    return ReadSubjectAltNames(extension.value, certificate);
  }
  if (std::ranges::equal(extension.oid, kSctOid)) {
    return ReadScts(extension.value, certificate);
  }
  if (IsFulcioOid(extension.oid)) {
    return ReadFulcio(extension.oid.back(), extension.value,
                      certificate.fulcio);
  }
  return true;
}

std::optional<X509Extension> ParseExtension(Bytes data) {
  DerReader fields(data);
  const auto oid = fields.Read(kOid);
  const auto critical = fields.Read(0x01);
  const auto value = fields.Read(kOctetString);
  if (!oid || (critical && critical->value.front() != 0xff) || !value ||
      !fields.empty()) {
    return std::nullopt;
  }
  return X509Extension{.oid = oid->value,
                       .critical = critical.has_value(),
                       .value = value->value};
}

bool ReadExtensions(Bytes value, X509Certificate& certificate) {
  const auto sequence = Only(value, kSequence);
  if (!sequence || sequence->value.empty()) {
    return false;
  }
  DerReader entries(sequence->value);
  while (!entries.empty()) {
    const auto entry = entries.Read(kSequence);
    if (!entry || certificate.extensions.size() >= kMaxExtensions) {
      return false;
    }
    const auto extension = ParseExtension(entry->value);
    if (!extension ||
        std::ranges::any_of(certificate.extensions,
                            [&](const auto& previous) {
                              return std::ranges::equal(extension->oid,
                                                        previous.oid);
                            }) ||
        !DecodeExtension(*extension, certificate)) {
      return false;
    }
    certificate.extensions.push_back(*extension);
  }
  return true;
}

bool ValidUniqueId(Bytes value) {
  if (value.empty() || value.front() > 7) {
    return false;
  }
  return value.front() == 0 ||
         (value.size() > 1 &&
          (value.back() & ((1U << value.front()) - 1U)) == 0);
}

std::optional<unsigned> ReadVersion(DerReader& reader) {
  const auto explicit_version = reader.Read(0xa0);
  if (!explicit_version) {
    return 1;
  }
  const auto integer = Only(explicit_version->value, 0x02);
  if (!integer || integer->value.size() != 1 || integer->value.front() < 1 ||
      integer->value.front() > 2) {
    return std::nullopt;
  }
  return 1U + integer->value.front();
}

bool ReadOptionalFields(DerReader& fields, unsigned version,
                        X509Certificate& certificate) {
  if (version >= 2) {
    for (const std::uint8_t tag : std::array<std::uint8_t, 2>{0x81, 0x82}) {
      const auto id = fields.Read(tag);
      if (id && !ValidUniqueId(id->value)) {
        return false;
      }
    }
  }
  if (version == 3) {
    const auto extensions = fields.Read(0xa3);
    if (extensions && !ReadExtensions(extensions->value, certificate)) {
      return false;
    }
  }
  return fields.empty();
}

bool ReadTbs(Bytes value, X509Certificate& certificate) {
  DerReader fields(value);
  const auto version = ReadVersion(fields);
  const auto serial = fields.Read(0x02);
  const auto algorithm = fields.Read(kSequence);
  const auto issuer = fields.Read(kSequence);
  const auto validity = fields.Read(kSequence);
  const auto subject = fields.Read(kSequence);
  const auto key = fields.Read(kSequence);
  if (!version || !serial || serial->value.empty() ||
      serial->value.size() > 20 || serial->value.front() >= 128 ||
      (serial->value.size() == 1 && serial->value.front() == 0)) {
    return false;
  }
  if (!algorithm ||
      !std::ranges::equal(algorithm->encoded,
                          certificate.signature_algorithm) ||
      !issuer || issuer->value.empty() || !IsName(*issuer) || !validity ||
      !ReadValidity(validity->value, certificate) || !subject ||
      !IsName(*subject) || !key || !IsPublicKeyInfo(*key)) {
    return false;
  }
  certificate.serial_number = serial->value;
  certificate.issuer_name = issuer->encoded;
  certificate.subject_name = subject->encoded;
  certificate.subject_public_key_info = key->encoded;
  if (!ReadOptionalFields(fields, *version, certificate)) {
    return false;
  }
  return !subject->value.empty() ||
         std::ranges::any_of(certificate.extensions, [](const auto& ext) {
           return ext.critical &&
                  std::ranges::equal(ext.oid, kSubjectAltNameOid);
         });
}

}

std::optional<X509Certificate> ReadX509Certificate(Bytes encoded) {
  const auto outer = Only(encoded, kSequence);
  if (!outer || !ValidateDer(encoded)) {
    return std::nullopt;
  }
  DerReader fields(outer->value);
  const auto tbs = fields.Read(kSequence);
  const auto algorithm = fields.Read(kSequence);
  const auto signature = fields.Read(0x03);
  if (!tbs || !algorithm || !IsAlgorithm(*algorithm) || !signature ||
      signature->value.size() < 2 || signature->value.front() != 0 ||
      !fields.empty()) {
    return std::nullopt;
  }
  X509Certificate certificate;
  certificate.tbs_certificate = tbs->encoded;
  certificate.signature_algorithm = algorithm->encoded;
  certificate.signature = signature->value.subspan(1);
  if (!ReadTbs(tbs->value, certificate)) {
    return std::nullopt;
  }
  return certificate;
}

}
