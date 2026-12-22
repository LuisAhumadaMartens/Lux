#include "umbra/base/timestamp_token.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "umbra/base/der_reader.h"

namespace umbra::base {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::array<std::uint8_t, 9> kSignedDataOid{
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x02};
constexpr std::array<std::uint8_t, 11> kTstInfoOid{
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x10, 0x01, 0x04};
constexpr std::array<std::uint8_t, 9> kContentTypeOid{
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x03};
constexpr std::array<std::uint8_t, 9> kMessageDigestOid{
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x04};

std::optional<DerElement> ReadSingle(Bytes input, std::uint8_t tag) {
  DerReader reader(input);
  const auto element = reader.Read(tag);
  return reader.empty() ? element : std::nullopt;
}

bool ReadOid(DerReader& reader, Bytes expected) {
  const auto oid = reader.Read(0x06);
  return oid && std::ranges::equal(oid->value, expected);
}

bool IsByte(const DerElement& element, std::uint8_t byte) {
  return element.value.size() == 1 && element.value.front() == byte;
}

struct AlgorithmIdentifier {
  Bytes der;
  Bytes oid;
  Bytes parameters;
};

std::optional<AlgorithmIdentifier> ReadAlgorithm(DerReader& reader) {
  const auto algorithm = reader.Read(0x30);
  if (!algorithm) {
    return std::nullopt;
  }
  DerReader fields(algorithm->value);
  const auto oid = fields.Read(0x06);
  const auto parameters = fields.Read();
  if (!oid || !fields.empty()) {
    return std::nullopt;
  }
  return AlgorithmIdentifier{
      .der = algorithm->encoded,
      .oid = oid->value,
      .parameters = parameters ? parameters->encoded : Bytes{}};
}

bool ReadImprint(Bytes input, TimestampToken& token) {
  DerReader fields(input);
  const auto algorithm = ReadAlgorithm(fields);
  const auto digest = fields.Read(0x04);
  if (!algorithm || !digest || digest->value.empty() || !fields.empty()) {
    return false;
  }
  token.imprint_algorithm_der = algorithm->der;
  token.message_imprint = digest->value;
  return true;
}

bool IsSubsecond(Bytes integer) {
  if (integer.empty() || integer.size() > 2 || (integer.front() & 0x80U) != 0) {
    return false;
  }
  if (integer.size() == 1) {
    return integer.front() != 0;
  }
  return (integer.front() != 0 || integer.back() >= 128) &&
         (integer.front() * 256) + integer.back() <= 999;
}

bool IsAccuracy(Bytes input) {
  DerReader fields(input);
  const auto seconds = fields.Read(0x02);
  const auto millis = fields.Read(0x80);
  const auto micros = fields.Read(0x81);
  return (!seconds || (seconds->value.front() & 0x80U) == 0) &&
         (!millis || IsSubsecond(millis->value)) &&
         (!micros || IsSubsecond(micros->value)) && fields.empty();
}

bool IsGeneralName(Bytes input) {
  DerReader name(input);
  const auto field = name.Read();
  constexpr std::array<std::uint8_t, 9> kTags{0xa0, 0x81, 0x82, 0xa3, 0xa4,
                                              0xa5, 0x86, 0x87, 0x88};
  return field && name.empty() &&
         std::ranges::find(kTags, field->tag) != kTags.end();
}

bool IsNoncriticalExtensionList(Bytes input) {
  DerReader list(input);
  if (list.empty()) {
    return false;
  }
  while (!list.empty()) {
    const auto extension = list.Read(0x30);
    if (!extension) {
      return false;
    }
    DerReader fields(extension->value);
    if (!fields.Read(0x06)) {
      return false;
    }
    if (!fields.Read(0x04) || !fields.empty()) {
      return false;
    }
  }
  return true;
}

bool ReadTstInfo(Bytes encoded, TimestampToken& token) {
  if (!ValidateDer(encoded)) {
    return false;
  }
  const auto sequence = ReadSingle(encoded, 0x30);
  if (!sequence) {
    return false;
  }
  DerReader fields(sequence->value);
  const auto version = fields.Read(0x02);
  const auto policy = fields.Read(0x06);
  const auto imprint = fields.Read(0x30);
  const auto serial = fields.Read(0x02);
  const auto time = fields.Read(0x18);
  if (!version || !IsByte(*version, 1) || !policy || !imprint || !serial ||
      !time || !ReadImprint(imprint->value, token)) {
    return false;
  }
  const auto accuracy = fields.Read(0x30);
  const auto ordering = fields.Read(0x01);
  static_cast<void>(fields.Read(0x02));
  const auto tsa = fields.Read(0xa0);
  const auto extensions = fields.Read(0xa1);
  if (!fields.empty() || (accuracy && !IsAccuracy(accuracy->value)) ||
      (ordering && !IsByte(*ordering, 0xff)) ||
      (tsa && !IsGeneralName(tsa->value)) ||
      (extensions && !IsNoncriticalExtensionList(extensions->value))) {
    return false;
  }
  token.tst_info_der = encoded;
  token.policy_oid = policy->value;
  token.serial_number = serial->value;
  token.generation_time = std::string_view(
      reinterpret_cast<const char*>(time->value.data()), time->value.size());
  return true;
}

bool ReadEncapsulatedInfo(Bytes input, TimestampToken& token) {
  DerReader fields(input);
  if (!ReadOid(fields, kTstInfoOid)) {
    return false;
  }
  const auto content = fields.Read(0xa0);
  if (!content || !fields.empty()) {
    return false;
  }
  const auto octets = ReadSingle(content->value, 0x04);
  return octets && ReadTstInfo(octets->value, token);
}

bool ReadAttributes(Bytes input, TimestampToken* token) {
  DerReader attributes(input);
  Bytes previous;
  if (attributes.empty()) {
    return false;
  }
  bool has_content_type = false;
  while (!attributes.empty()) {
    const auto attribute = attributes.Read(0x30);
    if (!attribute ||
        std::ranges::lexicographical_compare(attribute->encoded, previous)) {
      return false;
    }
    previous = attribute->encoded;
    DerReader fields(attribute->value);
    const auto oid = fields.Read(0x06);
    const auto values = fields.Read(0x31);
    if (!oid || !values || values->value.empty() || !fields.empty()) {
      return false;
    }
    if (token == nullptr) {
      continue;
    }
    if (std::ranges::equal(oid->value, kContentTypeOid)) {
      const auto type = ReadSingle(values->value, 0x06);
      if (has_content_type || !type ||
          !std::ranges::equal(type->value, kTstInfoOid)) {
        return false;
      }
      has_content_type = true;
    } else if (std::ranges::equal(oid->value, kMessageDigestOid)) {
      const auto digest = ReadSingle(values->value, 0x04);
      if (!token->signed_message_digest.empty() || !digest ||
          digest->value.empty()) {
        return false;
      }
      token->signed_message_digest = digest->value;
    }
  }
  return token == nullptr ||
         (has_content_type && !token->signed_message_digest.empty());
}

bool IsSignerIdentifier(const DerElement& version, const DerElement& id) {
  if (id.tag == 0x80) {
    return IsByte(version, 3) && !id.value.empty();
  }
  if (id.tag != 0x30 || !IsByte(version, 1)) {
    return false;
  }
  DerReader issuer_and_serial(id.value);
  return issuer_and_serial.Read(0x30) && issuer_and_serial.Read(0x02) &&
         issuer_and_serial.empty();
}

bool IsShaDigest(Bytes oid) {
  constexpr std::array<std::uint8_t, 5> kSha1{0x2b, 0x0e, 0x03, 0x02, 0x1a};
  constexpr std::array<std::uint8_t, 8> kSha2Prefix{0x60, 0x86, 0x48, 0x01,
                                                    0x65, 0x03, 0x04, 0x02};
  return std::ranges::equal(oid, kSha1) ||
         (oid.size() == kSha2Prefix.size() + 1 && oid.back() >= 1 &&
          oid.back() <= 6 &&
          std::ranges::equal(oid.first(kSha2Prefix.size()), kSha2Prefix));
}

bool SameDigest(const AlgorithmIdentifier& left,
                const AlgorithmIdentifier& right) {
  if (!std::ranges::equal(left.oid, right.oid)) {
    return false;
  }
  if (std::ranges::equal(left.parameters, right.parameters)) {
    return true;
  }
  constexpr std::array<std::uint8_t, 2> kNull{0x05, 0x00};
  return IsShaDigest(left.oid) &&
         (left.parameters.empty() ||
          std::ranges::equal(left.parameters, kNull)) &&
         (right.parameters.empty() ||
          std::ranges::equal(right.parameters, kNull));
}

bool ListsDigest(Bytes input, const AlgorithmIdentifier& digest) {
  DerReader algorithms(input);
  bool listed = false;
  while (!algorithms.empty()) {
    const auto algorithm = ReadAlgorithm(algorithms);
    if (!algorithm) {
      return false;
    }
    listed = listed || SameDigest(digest, *algorithm);
  }
  return listed;
}

bool HasSignedX509Objects(Bytes input) {
  DerReader objects(input);
  Bytes previous;
  if (objects.empty()) {
    return false;
  }
  while (!objects.empty()) {
    const auto object = objects.Read(0x30);
    if (!object ||
        std::ranges::lexicographical_compare(object->encoded, previous)) {
      return false;
    }
    previous = object->encoded;
    DerReader fields(object->value);
    if (!fields.Read(0x30) || !ReadAlgorithm(fields) || !fields.Read(0x03) ||
        !fields.empty()) {
      return false;
    }
  }
  return true;
}

bool ReadSigner(Bytes input, Bytes digest_algorithms, TimestampToken& token) {
  const auto signer = ReadSingle(input, 0x30);
  if (!signer) {
    return false;
  }
  DerReader fields(signer->value);
  const auto version = fields.Read(0x02);
  const auto identifier = fields.Read();
  const auto digest = ReadAlgorithm(fields);
  const auto attributes = fields.Read(0xa0);
  const auto algorithm = ReadAlgorithm(fields);
  const auto signature = fields.Read(0x04);
  const auto unsigned_attributes = fields.Read(0xa1);
  if (!version || !identifier || !IsSignerIdentifier(*version, *identifier) ||
      !digest || !ListsDigest(digest_algorithms, *digest) || !attributes ||
      !ReadAttributes(attributes->value, &token) || !algorithm || !signature ||
      signature->value.empty() ||
      (unsigned_attributes &&
       !ReadAttributes(unsigned_attributes->value, nullptr)) ||
      !fields.empty()) {
    return false;
  }
  token.signer_identifier_der = identifier->encoded;
  token.signer_digest_algorithm_der = digest->der;
  token.signed_attributes_implicit_der = attributes->encoded;
  token.signature_algorithm_der = algorithm->der;
  token.signature = signature->value;
  return true;
}

bool ReadSignedData(Bytes input, TimestampToken& token) {
  const auto sequence = ReadSingle(input, 0x30);
  if (!sequence) {
    return false;
  }
  DerReader fields(sequence->value);
  const auto version = fields.Read(0x02);
  const auto digests = fields.Read(0x31);
  const auto encapsulated = fields.Read(0x30);
  const auto certificates = fields.Read(0xa0);
  const auto revocations = fields.Read(0xa1);
  const auto signers = fields.Read(0x31);
  if (!version || !IsByte(*version, 3) || !digests || !encapsulated ||
      !signers || !fields.empty() ||
      (certificates && !HasSignedX509Objects(certificates->value)) ||
      (revocations && !HasSignedX509Objects(revocations->value))) {
    return false;
  }
  if (certificates) {
    token.certificate_set_contents = certificates->value;
  }
  return ReadEncapsulatedInfo(encapsulated->value, token) &&
         ReadSigner(signers->value, digests->value, token);
}

bool IsGranted(Bytes status_info) {
  DerReader fields(status_info);
  const auto status = fields.Read(0x02);
  if (!status || (!IsByte(*status, 0) && !IsByte(*status, 1))) {
    return false;
  }
  if (const auto text = fields.Read(0x30)) {
    DerReader messages(text->value);
    if (messages.empty()) {
      return false;
    }
    while (!messages.empty()) {
      if (!messages.Read(0x0c)) {
        return false;
      }
    }
  }
  return fields.empty();
}

}

std::optional<TimestampToken> ReadTimestampToken(Bytes input) {
  if (!ValidateDer(input)) {
    return std::nullopt;
  }
  auto content_info = ReadSingle(input, 0x30);
  if (!content_info) {
    return std::nullopt;
  }
  DerReader response(content_info->value);
  if (const auto status = response.Read(0x30)) {
    content_info = response.Read(0x30);
    if (!IsGranted(status->value) || !content_info || !response.empty()) {
      return std::nullopt;
    }
  }
  DerReader fields(content_info->value);
  if (!ReadOid(fields, kSignedDataOid)) {
    return std::nullopt;
  }
  const auto content = fields.Read(0xa0);
  TimestampToken token{};
  if (!content || !fields.empty() || !ReadSignedData(content->value, token)) {
    return std::nullopt;
  }
  token.content_info_der = content_info->encoded;
  return token;
}

}
