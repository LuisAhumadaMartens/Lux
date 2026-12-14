#include "umbra/drm/clear_key.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/sample_decryption.h"

namespace umbra::drm {
namespace {

using Block = std::array<uint8_t, 16>;

constexpr ClearKeyId kKeyIdA = {0xa7, 0xe6, 0x1c, 0x37, 0x3e, 0x21, 0x90, 0x33,
                                0xc2, 0x10, 0x91, 0xfa, 0x60, 0x7b, 0xf3, 0xb8};
constexpr ClearKeyId kKeyIdB = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                                0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
constexpr std::string_view kLicence =
    R"({"keys":[{"kty":"oct","kid":"p-YcNz4hkDPCEJH6YHvzuA",)"
    R"("k":"dqbGXF6nYgRr10mi5jLMuw"}],"type":"temporary"})";

std::vector<uint8_t> Bytes(std::string_view text) {
  return {text.begin(), text.end()};
}

std::vector<uint8_t> Pattern(size_t size) {
  std::vector<uint8_t> bytes(size);
  for (size_t index = 0; index < size; ++index) {
    bytes[index] = static_cast<uint8_t>((index * 31) + 7);
  }
  return bytes;
}

uint8_t Xor(uint8_t left, uint8_t right) {
  return static_cast<uint8_t>(left ^ right);
}

class ToyCipher final : public penumbra::Aes128Cipher {
 public:
  explicit ToyCipher(std::span<const uint8_t> key) {
    std::ranges::copy(key, key_.begin());
  }

  [[nodiscard]] Block Encrypt(Block block) const {
    std::ranges::transform(block, key_, block.begin(),
                           [](uint8_t byte, uint8_t key) {
                             return static_cast<uint8_t>((byte ^ key) + 1);
                           });
    return block;
  }

  [[nodiscard]] Block DecryptBlock(Block block) const {
    std::ranges::transform(block, key_, block.begin(),
                           [](uint8_t byte, uint8_t key) {
                             return static_cast<uint8_t>((byte - 1) ^ key);
                           });
    return block;
  }

  bool DecryptCtr(std::span<const uint8_t> counter,
                  std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    if (fail || counter.size() != 16 || input.size() != output.size()) {
      return false;
    }
    Block value{};
    std::ranges::copy(counter, value.begin());
    for (size_t offset = 0; offset < input.size(); offset += 16) {
      const Block stream = Encrypt(value);
      const size_t length = std::min<size_t>(16, input.size() - offset);
      std::ranges::transform(input.subspan(offset, length),
                             std::span<const uint8_t>(stream).first(length),
                             output.subspan(offset).begin(), Xor);
      for (uint8_t& byte : std::views::reverse(value)) {
        if (++byte != 0) {
          break;
        }
      }
    }
    return true;
  }

  bool DecryptCbc(std::span<const uint8_t> iv, std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    if (fail || iv.size() != 16 || input.size() % 16 != 0 ||
        input.size() != output.size()) {
      return false;
    }
    Block previous{};
    std::ranges::copy(iv, previous.begin());
    for (size_t offset = 0; offset < input.size(); offset += 16) {
      Block cipher{};
      std::ranges::copy(input.subspan(offset, 16), cipher.begin());
      std::ranges::transform(DecryptBlock(cipher), previous,
                             output.subspan(offset).begin(), Xor);
      previous = cipher;
    }
    return true;
  }

  void EncryptCbcBlocks(const Block& iv, std::span<uint8_t> bytes,
                        const std::vector<size_t>& block_offsets) const {
    Block previous = iv;
    for (const size_t offset : block_offsets) {
      Block plain{};
      std::ranges::transform(bytes.subspan(offset, 16), previous, plain.begin(),
                             Xor);
      previous = Encrypt(plain);
      std::ranges::copy(previous, bytes.subspan(offset).begin());
    }
  }

  bool fail = false;

 private:
  Block key_{};
};

class ToyProvider final : public penumbra::CryptoProvider {
 public:
  std::unique_ptr<penumbra::Aes128CbcDecryptor> CreateAes128CbcDecryptor(
      std::span<const uint8_t> key, std::span<const uint8_t> iv) override {
    static_cast<void>(key);
    static_cast<void>(iv);
    return nullptr;
  }
  std::unique_ptr<penumbra::Aes128Cipher> CreateAes128Cipher(
      std::span<const uint8_t> key) override {
    ++created;
    return key.size() == 16 ? std::make_unique<ToyCipher>(key) : nullptr;
  }
  int created = 0;
};

void CtrEncryptRanges(ToyCipher& cipher, const Block& counter,
                      std::span<uint8_t> sample,
                      const std::vector<std::pair<size_t, size_t>>& ranges) {
  std::vector<uint8_t> joined;
  for (const auto& [offset, size] : ranges) {
    const std::span<const uint8_t> range = sample.subspan(offset, size);
    joined.insert(joined.end(), range.begin(), range.end());
  }
  ASSERT_TRUE(cipher.DecryptCtr(counter, joined, joined));
  size_t position = 0;
  for (const auto& [offset, size] : ranges) {
    std::ranges::copy(std::span<const uint8_t>(joined).subspan(position, size),
                      sample.subspan(offset).begin());
    position += size;
  }
}

penumbra::EncryptionInfo Info(
    penumbra::EncryptionScheme scheme, std::vector<uint8_t> iv,
    std::vector<penumbra::SubsampleEntry> subsamples,
    std::optional<penumbra::EncryptionPattern> pattern = std::nullopt) {
  return {.scheme = scheme,
          .key_id = kKeyIdA,
          .iv = std::move(iv),
          .subsamples = std::move(subsamples),
          .pattern = pattern};
}

const Block kToyKey = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
const Block kIv = {0xf0, 0xe1, 0xd2, 0xc3, 0xb4, 0xa5, 0x96, 0x87,
                   0x78, 0x69, 0x5a, 0x4b, 0x3c, 0x2d, 0x1e, 0x0f};

TEST(SampleDecryptionTest, CencCounterRunsAcrossSubsamples) {
  ToyCipher cipher(kToyKey);
  const std::vector<uint8_t> plain = Pattern(5 + 37 + 3 + 29 + 10);
  std::vector<uint8_t> sample = plain;
  const std::vector<uint8_t> iv = {9, 8, 7, 6, 5, 4, 3, 2};
  Block counter{};
  std::ranges::copy(iv, counter.begin());
  CtrEncryptRanges(cipher, counter, sample, {{5, 37}, {45, 29}});
  ASSERT_NE(sample, plain);
  const auto info =
      Info(penumbra::EncryptionScheme::kCenc, iv, {{5, 37}, {3, 29}, {10, 0}});
  ASSERT_TRUE(DecryptSample(info, cipher, sample).ok());
  EXPECT_EQ(sample, plain);
}

TEST(SampleDecryptionTest, CencWithoutSubsamplesDecryptsTheWholeSample) {
  ToyCipher cipher(kToyKey);
  const std::vector<uint8_t> plain = Pattern(70);
  std::vector<uint8_t> sample = plain;
  CtrEncryptRanges(cipher, kIv, sample, {{0, 70}});
  const auto info =
      Info(penumbra::EncryptionScheme::kCenc, {kIv.begin(), kIv.end()}, {});
  ASSERT_TRUE(DecryptSample(info, cipher, sample).ok());
  EXPECT_EQ(sample, plain);
}

TEST(SampleDecryptionTest, CbcsPatternResetsTheIvPerSubsample) {
  ToyCipher cipher(kToyKey);
  const std::vector<uint8_t> plain = Pattern(5 + 200 + 3 + 50);
  std::vector<uint8_t> sample = plain;
  cipher.EncryptCbcBlocks(kIv, sample, {5, 5 + 160});
  cipher.EncryptCbcBlocks(kIv, sample, {208});
  const auto info = Info(
      penumbra::EncryptionScheme::kCbcs, {kIv.begin(), kIv.end()},
      {{5, 200}, {3, 50}},
      penumbra::EncryptionPattern{.crypt_byte_block = 1, .skip_byte_block = 9});
  ASSERT_TRUE(DecryptSample(info, cipher, sample).ok());
  EXPECT_EQ(sample, plain);
}

TEST(SampleDecryptionTest, CbcsShortFinalCryptRunAndPartialBlockStayCorrect) {
  ToyCipher cipher(kToyKey);
  const std::vector<uint8_t> plain = Pattern((4 * 16) + 7);
  std::vector<uint8_t> sample = plain;
  cipher.EncryptCbcBlocks(kIv, sample, {0, 16, 48});
  const auto info = Info(
      penumbra::EncryptionScheme::kCbcs, {kIv.begin(), kIv.end()},
      {{0, (4 * 16) + 7}},
      penumbra::EncryptionPattern{.crypt_byte_block = 2, .skip_byte_block = 1});
  ASSERT_TRUE(DecryptSample(info, cipher, sample).ok());
  EXPECT_EQ(sample, plain);
}

TEST(SampleDecryptionTest, CbcsWithoutAPatternEncryptsEveryWholeBlock) {
  ToyCipher cipher(kToyKey);
  const std::vector<uint8_t> plain = Pattern((3 * 16) + 5);
  std::vector<uint8_t> sample = plain;
  cipher.EncryptCbcBlocks(kIv, sample, {0, 16, 32});
  const auto info = Info(
      penumbra::EncryptionScheme::kCbcs, {kIv.begin(), kIv.end()}, {},
      penumbra::EncryptionPattern{.crypt_byte_block = 0, .skip_byte_block = 0});
  ASSERT_TRUE(DecryptSample(info, cipher, sample).ok());
  EXPECT_EQ(sample, plain);
}

TEST(SampleDecryptionTest, BadLayoutsAndCipherFailuresAreErrors) {
  ToyCipher cipher(kToyKey);
  std::vector<uint8_t> sample = Pattern(40);
  const std::vector<uint8_t> original = sample;
  const auto mismatch = Info(penumbra::EncryptionScheme::kCenc,
                             {1, 2, 3, 4, 5, 6, 7, 8}, {{4, 30}});
  EXPECT_EQ(DecryptSample(mismatch, cipher, sample).code(),
            absl::StatusCode::kInvalidArgument);
  const auto short_iv =
      Info(penumbra::EncryptionScheme::kCbcs, {1, 2, 3, 4, 5, 6, 7, 8}, {});
  EXPECT_EQ(DecryptSample(short_iv, cipher, sample).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(sample, original);
  cipher.fail = true;
  const auto valid = Info(penumbra::EncryptionScheme::kCenc,
                          {1, 2, 3, 4, 5, 6, 7, 8}, {{4, 36}});
  EXPECT_EQ(DecryptSample(valid, cipher, sample).code(),
            absl::StatusCode::kInternal);
}

TEST(ClearKeyFormatTest, KeyIdsInitDataBecomesALicenceRequest) {
  const auto ids = ClearKeyIdsFromInitData(
      InitDataType::kKeyIds,
      Bytes(R"({"kids":["p-YcNz4hkDPCEJH6YHvzuA","ABEiM0RVZneImaq7zN3u_w",)"
            R"("p-YcNz4hkDPCEJH6YHvzuA"]})"));
  ASSERT_TRUE(ids.ok()) << ids.status();
  ASSERT_EQ(ids->size(), 2U);
  EXPECT_EQ((*ids)[0], kKeyIdA);
  EXPECT_EQ((*ids)[1], kKeyIdB);
  EXPECT_EQ(ClearKeyLicenseRequest(*ids),
            R"({"kids":["p-YcNz4hkDPCEJH6YHvzuA","ABEiM0RVZneImaq7zN3u_w"],)"
            R"("type":"temporary"})");
}

void PutBigEndian32(std::vector<uint8_t>& bytes, size_t offset, size_t value) {
  for (size_t index = 0; index < 4; ++index) {
    bytes[offset + index] = static_cast<uint8_t>(value >> (24 - (8 * index)));
  }
}

std::vector<uint8_t> PsshBox(const ClearKeyId& system_id,
                             const std::vector<ClearKeyId>& key_ids) {
  std::vector<uint8_t> box = {0, 0, 0, 0, 'p', 's', 's', 'h', 1, 0, 0, 0};
  box.insert(box.end(), system_id.begin(), system_id.end());
  const size_t count_offset = box.size();
  box.insert(box.end(), {0, 0, 0, 0});
  PutBigEndian32(box, count_offset, key_ids.size());
  for (const ClearKeyId& id : key_ids) {
    box.insert(box.end(), id.begin(), id.end());
  }
  box.insert(box.end(), {0, 0, 0, 0});
  PutBigEndian32(box, 0, box.size());
  return box;
}

ClearKeyId NumberedKeyId(size_t number) {
  ClearKeyId id{};
  id[14] = static_cast<uint8_t>(number >> 8);
  id[15] = static_cast<uint8_t>(number);
  return id;
}

std::string EncodedKeyId(const ClearKeyId& id) {
  return absl::WebSafeBase64Escape(
      std::string_view(reinterpret_cast<const char*>(id.data()), id.size()));
}

std::string KeyIdsJson(size_t count) {
  std::string json = R"({"kids":[)";
  for (size_t index = 0; index < count; ++index) {
    absl::StrAppend(&json, index == 0 ? "" : ",", "\"",
                    EncodedKeyId(NumberedKeyId(index)), "\"");
  }
  absl::StrAppend(&json, "]}");
  return json;
}

std::string LicenceWithKeys(size_t count) {
  std::string json = R"({"keys":[)";
  for (size_t index = 0; index < count; ++index) {
    absl::StrAppend(&json, index == 0 ? "" : ",", R"({"kty":"oct","kid":")",
                    EncodedKeyId(NumberedKeyId(index)),
                    R"(","k":"dqbGXF6nYgRr10mi5jLMuw"})");
  }
  absl::StrAppend(&json, "]}");
  return json;
}

TEST(ClearKeyFormatTest, CencInitDataUsesCommonPsshKeyIdsOnly) {
  constexpr ClearKeyId kCommon = {0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2,
                                  0x4d, 0x02, 0xac, 0xe3, 0x3c, 0x1e,
                                  0x52, 0xe2, 0xfb, 0x4b};
  constexpr ClearKeyId kWidevine = {0xed, 0xef, 0x8b, 0xa9, 0x79, 0xd6,
                                    0x4a, 0xce, 0xa3, 0xc8, 0x27, 0xdc,
                                    0xd5, 0x1d, 0x21, 0xed};
  std::vector<uint8_t> init = PsshBox(kWidevine, {kKeyIdB});
  const std::vector<uint8_t> common = PsshBox(kCommon, {kKeyIdA});
  init.insert(init.end(), common.begin(), common.end());
  const auto ids = ClearKeyIdsFromInitData(InitDataType::kCenc, init);
  ASSERT_TRUE(ids.ok()) << ids.status();
  ASSERT_EQ(ids->size(), 1U);
  EXPECT_EQ((*ids)[0], kKeyIdA);

  EXPECT_FALSE(ClearKeyIdsFromInitData(InitDataType::kCenc,
                                       PsshBox(kWidevine, {kKeyIdB}))
                   .ok());
  init.resize(init.size() - 3);
  EXPECT_FALSE(ClearKeyIdsFromInitData(InitDataType::kCenc, init).ok());
}

TEST(ClearKeyFormatTest, CencInitDataOverTheKeyIdLimitIsRejected) {
  constexpr ClearKeyId kCommon = {0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2,
                                  0x4d, 0x02, 0xac, 0xe3, 0x3c, 0x1e,
                                  0x52, 0xe2, 0xfb, 0x4b};
  std::vector<ClearKeyId> ids;
  ids.reserve(kMaxClearKeyIds + 2);
  for (size_t index = 0; index < kMaxClearKeyIds; ++index) {
    ids.push_back(NumberedKeyId(index));
  }
  ids.push_back(NumberedKeyId(0));
  EXPECT_TRUE(
      ClearKeyIdsFromInitData(InitDataType::kCenc, PsshBox(kCommon, ids)).ok());
  ids.push_back(NumberedKeyId(kMaxClearKeyIds));
  EXPECT_EQ(ClearKeyIdsFromInitData(InitDataType::kCenc, PsshBox(kCommon, ids))
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(ClearKeyFormatTest, TruncatedKeyIdsInitDataIsRejected) {
  const std::string complete = KeyIdsJson(3);
  for (size_t cut = 1; cut < complete.size(); ++cut) {
    EXPECT_FALSE(ClearKeyIdsFromInitData(
                     InitDataType::kKeyIds,
                     Bytes(std::string_view(complete).substr(0, cut)))
                     .ok())
        << cut;
  }
  EXPECT_TRUE(
      ClearKeyIdsFromInitData(InitDataType::kKeyIds, Bytes(complete)).ok());
  EXPECT_FALSE(ClearKeyIdsFromInitData(
                   InitDataType::kKeyIds,
                   Bytes(R"({"kids":{"0":"p-YcNz4hkDPCEJH6YHvzuA"}})"))
                   .ok());
  EXPECT_FALSE(ClearKeyIdsFromInitData(
                   InitDataType::kKeyIds,
                   Bytes(R"({"kids":["p-YcNz4hkDPCEJH6YHvzuA"],"n":bogus})"))
                   .ok());
}

TEST(ClearKeyFormatTest, KeyIdsInitDataOverTheLimitIsRejected) {
  const auto at_limit = ClearKeyIdsFromInitData(
      InitDataType::kKeyIds, Bytes(KeyIdsJson(kMaxClearKeyIds)));
  ASSERT_TRUE(at_limit.ok()) << at_limit.status();
  EXPECT_EQ(at_limit->size(), kMaxClearKeyIds);
  EXPECT_EQ(ClearKeyIdsFromInitData(InitDataType::kKeyIds,
                                    Bytes(KeyIdsJson(kMaxClearKeyIds + 1)))
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(ClearKeyFormatTest, UnusableInitDataIsRejected) {
  EXPECT_FALSE(
      ClearKeyIdsFromInitData(InitDataType::kKeyIds, Bytes(R"({"kids":[]})"))
          .ok());
  EXPECT_FALSE(ClearKeyIdsFromInitData(InitDataType::kKeyIds,
                                       Bytes(R"({"kids":["AAAA"]})"))
                   .ok());
  EXPECT_FALSE(
      ClearKeyIdsFromInitData(InitDataType::kKeyIds, Bytes("not json")).ok());
  EXPECT_EQ(ClearKeyIdsFromInitData(InitDataType::kSkd, Bytes("skd://x"))
                .status()
                .code(),
            absl::StatusCode::kUnimplemented);
}

TEST(ClearKeyFormatTest, JwkSetLicencesYieldKeys) {
  const auto keys = ParseClearKeyLicense(Bytes(kLicence));
  ASSERT_TRUE(keys.ok()) << keys.status();
  ASSERT_EQ(keys->size(), 1U);
  EXPECT_EQ((*keys)[0].key_id, kKeyIdA);
  const std::array<uint8_t, 16> expected = {0x76, 0xa6, 0xc6, 0x5c, 0x5e, 0xa7,
                                            0x62, 0x04, 0x6b, 0xd7, 0x49, 0xa2,
                                            0xe6, 0x32, 0xcc, 0xbb};
  EXPECT_EQ((*keys)[0].key, expected);

  EXPECT_FALSE(ParseClearKeyLicense(Bytes(R"({"keys":[]})")).ok());
  EXPECT_FALSE(ParseClearKeyLicense(
                   Bytes(R"({"keys":[{"kty":"RSA","kid":"p-YcNz4hkDPCEJH6Y)"
                         R"(HvzuA","k":"dqbGXF6nYgRr10mi5jLMuw"}]})"))
                   .ok());
  EXPECT_FALSE(ParseClearKeyLicense(
                   Bytes(R"({"keys":[{"kty":"oct","kid":"p-YcNz4hkDPCEJH6Y)"
                         R"(HvzuA"}]})"))
                   .ok());
}

TEST(ClearKeyFormatTest, LicencesWithBadElementsOrTooManyKeysAreRejected) {
  const std::string valid_a =
      R"({"kty":"oct","kid":"p-YcNz4hkDPCEJH6YHvzuA","k":"dqbGXF6nYgRr10mi5jLMuw"})";
  const std::string valid_b =
      R"({"kty":"oct","kid":"ABEiM0RVZneImaq7zN3u_w","k":"dqbGXF6nYgRr10mi5jLMuw"})";
  EXPECT_TRUE(ParseClearKeyLicense(Bytes(absl::StrCat(R"({"keys":[)", valid_a,
                                                      ",", valid_b, "]}")))
                  .ok());
  for (const std::string_view bad : {"null", "{}", "\"oct\"", "[]"}) {
    EXPECT_EQ(
        ParseClearKeyLicense(Bytes(absl::StrCat(R"({"keys":[)", valid_a, ",",
                                                bad, ",", valid_b, "]}")))
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument)
        << bad;
  }
  const std::string complete =
      absl::StrCat(R"({"keys":[)", valid_a, ",", valid_b, "]}");
  for (size_t cut = 1; cut < complete.size(); ++cut) {
    EXPECT_FALSE(
        ParseClearKeyLicense(Bytes(std::string_view(complete).substr(0, cut)))
            .ok())
        << cut;
  }
  EXPECT_TRUE(
      ParseClearKeyLicense(Bytes(absl::StrCat("\n", complete, "\n"))).ok());
  EXPECT_FALSE(ParseClearKeyLicense(Bytes(absl::StrCat(complete, "]"))).ok());
  EXPECT_FALSE(
      ParseClearKeyLicense(
          Bytes(absl::StrCat(R"({"extra":bogus,"keys":[)", valid_a, "]}")))
          .ok());
  EXPECT_FALSE(ParseClearKeyLicense(
                   Bytes(absl::StrCat(R"({"keys":{"0":)", valid_a, "}}")))
                   .ok());
  const auto at_limit = ParseClearKeyLicense(Bytes(LicenceWithKeys(256)));
  ASSERT_TRUE(at_limit.ok()) << at_limit.status();
  EXPECT_EQ(at_limit->size(), 256U);
  EXPECT_EQ(ParseClearKeyLicense(Bytes(LicenceWithKeys(257))).status().code(),
            absl::StatusCode::kInvalidArgument);
}

struct Lifecycle {
  Lifecycle() {
    provider = std::make_shared<ToyProvider>();
    backend = std::make_shared<ClearKeyBackend>(provider);
    const AccessResult access =
        KeySystemAccess::Request(std::string(kClearKeySystem),
                                 {.init_data_types = {InitDataType::kKeyIds},
                                  .session_types = {SessionType::kTemporary},
                                  .content_types = {"video/mp4"}},
                                 backend);
    EXPECT_TRUE(access.Succeeded());
    if (access.Succeeded()) {
      keys.emplace(access.access->CreateMediaKeys());
    }
  }

  MediaKeySession Open() {
    SessionCreateResult created = keys->CreateSession(SessionType::kTemporary);
    EXPECT_TRUE(created.Succeeded());
    return *created.session;
  }

  std::shared_ptr<ToyProvider> provider;
  std::shared_ptr<ClearKeyBackend> backend;
  std::optional<MediaKeys> keys;
};

TEST(ClearKeyBackendTest, SessionLifecycleLoadsUsesAndReleasesKeys) {
  Lifecycle f;
  MediaKeySession session = f.Open();
  std::optional<MessageEvent> message;
  std::vector<KeyInformation> statuses;
  session.SetMessageHandler(
      [&message](const MessageEvent& event) { message = event; });
  session.SetKeyStatusesHandler(
      [&statuses](const std::vector<KeyInformation>& value) {
        statuses = value;
      });
  std::optional<OperationResult> generated;
  session.GenerateRequest(
      InitDataType::kKeyIds, Bytes(R"({"kids":["p-YcNz4hkDPCEJH6YHvzuA"]})"),
      [&generated](OperationResult result) { generated = std::move(result); });
  ASSERT_TRUE(generated.has_value() && generated->Succeeded());
  ASSERT_TRUE(message.has_value());
  EXPECT_EQ(message->type, MessageType::kLicenseRequest);
  EXPECT_EQ(std::string(message->message.begin(), message->message.end()),
            R"({"kids":["p-YcNz4hkDPCEJH6YHvzuA"],"type":"temporary"})");
  EXPECT_FALSE(f.backend->HasKey(kKeyIdA));

  std::optional<OperationResult> updated;
  session.Update(Bytes(kLicence), [&updated](OperationResult result) {
    updated = std::move(result);
  });
  ASSERT_TRUE(updated.has_value() && updated->Succeeded());
  ASSERT_EQ(statuses.size(), 1U);
  EXPECT_EQ(statuses[0].status, KeyStatus::kUsable);
  EXPECT_EQ(statuses[0].key_id,
            std::vector<uint8_t>(kKeyIdA.begin(), kKeyIdA.end()));
  EXPECT_TRUE(f.backend->HasKey(kKeyIdA));

  ToyCipher reference(
      std::array<uint8_t, 16>{0x76, 0xa6, 0xc6, 0x5c, 0x5e, 0xa7, 0x62, 0x04,
                              0x6b, 0xd7, 0x49, 0xa2, 0xe6, 0x32, 0xcc, 0xbb});
  const std::vector<uint8_t> plain = Pattern(48);
  std::vector<uint8_t> sample = plain;
  CtrEncryptRanges(reference, kIv, sample, {{8, 40}});
  const auto info = Info(penumbra::EncryptionScheme::kCenc,
                         {kIv.begin(), kIv.end()}, {{8, 40}});
  ASSERT_TRUE(f.backend->Decrypt(info, sample).ok());
  EXPECT_EQ(sample, plain);

  std::optional<OperationResult> closed;
  session.Close(
      [&closed](OperationResult result) { closed = std::move(result); });
  ASSERT_TRUE(closed.has_value() && closed->Succeeded());
  EXPECT_FALSE(f.backend->HasKey(kKeyIdA));
  EXPECT_EQ(f.backend->Decrypt(info, sample).code(),
            absl::StatusCode::kNotFound);
}

TEST(ClearKeyBackendTest, KeysSharedBySessionsStayUntilTheLastCloses) {
  const Lifecycle f;
  std::vector<std::string> ids;
  for (int index = 0; index < 2; ++index) {
    const BackendSessionResult created =
        f.backend->CreateSession(SessionType::kTemporary);
    ASSERT_TRUE(created.Succeeded());
    ids.push_back(created.session_id);
    f.backend->Update(
        created.session_id, Bytes(kLicence),
        [](const std::vector<KeyInformation>&) {},
        [](const OperationResult& result) { EXPECT_TRUE(result.Succeeded()); });
  }
  EXPECT_NE(ids[0], ids[1]);
  f.backend->DestroySession(ids[0]);
  EXPECT_TRUE(f.backend->HasKey(kKeyIdA));
  f.backend->DestroySession(ids[1]);
  EXPECT_FALSE(f.backend->HasKey(kKeyIdA));
}

TEST(ClearKeyBackendTest, BadLicencesAndMissingCryptoAreDrmErrors) {
  Lifecycle f;
  MediaKeySession session = f.Open();
  session.SetMessageHandler([](const MessageEvent&) {});
  session.GenerateRequest(InitDataType::kKeyIds,
                          Bytes(R"({"kids":["p-YcNz4hkDPCEJH6YHvzuA"]})"),
                          [](const OperationResult&) {});
  std::optional<OperationResult> updated;
  session.Update(
      Bytes(R"({"keys":[{"kty":"oct"}]})"),
      [&updated](OperationResult result) { updated = std::move(result); });
  ASSERT_TRUE(updated.has_value());
  ASSERT_FALSE(updated->Succeeded());
  EXPECT_EQ(updated->error->code, base::ErrorCode::kDrmLicenseResponseInvalid);
  EXPECT_EQ(updated->error->category, base::ErrorCategory::kDrm);
  EXPECT_FALSE(f.backend->HasKey(kKeyIdA));

  ClearKeyBackend without_crypto(nullptr);
  const BackendSessionResult created =
      without_crypto.CreateSession(SessionType::kTemporary);
  ASSERT_TRUE(created.Succeeded());
  std::optional<OperationResult> failed;
  without_crypto.Update(
      created.session_id, Bytes(kLicence),
      [](const std::vector<KeyInformation>&) {},
      [&failed](OperationResult result) { failed = std::move(result); });
  ASSERT_TRUE(failed.has_value());
  ASSERT_FALSE(failed->Succeeded());
  EXPECT_EQ(failed->error->code, base::ErrorCode::kDrmConfigurationUnsupported);
}

TEST(ClearKeyBackendTest, GenerateRequestRejectsInitDataWithoutKeyIds) {
  const Lifecycle f;
  const BackendSessionResult created =
      f.backend->CreateSession(SessionType::kTemporary);
  ASSERT_TRUE(created.Succeeded());
  bool messaged = false;
  std::optional<OperationResult> result;
  f.backend->GenerateRequest(
      created.session_id, InitDataType::kKeyIds, Bytes(R"({"kids":[]})"),
      [&messaged](const MessageEvent&) { messaged = true; },
      [](const std::vector<KeyInformation>&) {},
      [&result](OperationResult value) { result = std::move(value); });
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->Succeeded());
  EXPECT_EQ(result->error->code, base::ErrorCode::kDrmConfigurationUnsupported);
  EXPECT_FALSE(messaged);
  EXPECT_EQ(f.backend->GetKeySystem(), "org.w3.clearkey");
}

}

constexpr std::string_view kLocalKeyA =
    "a7e61c373e219033c21091fa607bf3b8:76a6c65c5ea762046bd749a2e632ccbb";
const Block kLicenceKey = {0x76, 0xa6, 0xc6, 0x5c, 0x5e, 0xa7, 0x62, 0x04,
                           0x6b, 0xd7, 0x49, 0xa2, 0xe6, 0x32, 0xcc, 0xbb};

TEST(LocalClearKeysTest, HexPairsParseInEitherCase) {
  const std::vector<std::string> entries = {
      std::string(kLocalKeyA),
      "00112233445566778899AABBCCDDEEFF:0102030405060708090A0B0C0D0E0F10"};
  const auto keys = ParseLocalClearKeys(entries);
  ASSERT_TRUE(keys.ok()) << keys.status();
  ASSERT_EQ(keys->size(), 2U);
  EXPECT_EQ((*keys)[0].key_id, kKeyIdA);
  EXPECT_EQ((*keys)[0].key, kLicenceKey);
  EXPECT_EQ((*keys)[1].key_id, kKeyIdB);
  EXPECT_EQ((*keys)[1].key, kToyKey);
  EXPECT_TRUE(ParseLocalClearKeys({}).ok());
}

TEST(LocalClearKeysTest, MalformedRepeatedOrTooManyEntriesAreRejected) {
  for (const std::string& bad : std::vector<std::string>{
           "a7e61c373e219033c21091fa607bf3b876a6c65c5ea762046bd749a2e632ccbb",
           "a7e61c373e219033c21091fa607bf3b:76a6c65c5ea762046bd749a2e632ccbb",
           "a7e61c373e219033c21091fa607bf3b8:76a6c65c5ea762046bd749a2e632ccbbb",
           "g7e61c373e219033c21091fa607bf3b8:76a6c65c5ea762046bd749a2e632ccbb",
           "a7e61c373e219033c21091fa607bf3b8:76a6c65c5ea762046bd749a2e632ccbz",
           "a7e61c373e219033c21091fa607bf3b8:76a6c65c:5ea762046bd749a2e632cc",
           ""}) {
    const std::vector<std::string> entries = {bad};
    const auto keys = ParseLocalClearKeys(entries);
    EXPECT_EQ(keys.status().code(), absl::StatusCode::kInvalidArgument) << bad;
    EXPECT_EQ(keys.status().message().find("76a6c65c"), std::string::npos);
  }
  const std::vector<std::string> repeated = {std::string(kLocalKeyA),
                                             std::string(kLocalKeyA)};
  EXPECT_EQ(ParseLocalClearKeys(repeated).status().code(),
            absl::StatusCode::kInvalidArgument);
  std::vector<std::string> many;
  for (size_t index = 0; index <= 256; ++index) {
    many.push_back(absl::StrCat(
        absl::BytesToHexString(std::string_view(
            reinterpret_cast<const char*>(NumberedKeyId(index).data()), 16)),
        ":", "0102030405060708090a0b0c0d0e0f10"));
  }
  EXPECT_EQ(ParseLocalClearKeys(many).status().code(),
            absl::StatusCode::kInvalidArgument);
  many.pop_back();
  const auto at_limit = ParseLocalClearKeys(many);
  ASSERT_TRUE(at_limit.ok()) << at_limit.status();
  EXPECT_EQ(at_limit->size(), 256U);
}

TEST(LocalClearKeysTest, LocalKeysOutliveLicenceSessions) {
  const Lifecycle f;
  const std::vector<std::string> entries = {std::string(kLocalKeyA)};
  auto keys = ParseLocalClearKeys(entries);
  ASSERT_TRUE(keys.ok());
  ASSERT_TRUE(f.backend->AddLocalKeys(*std::move(keys)).ok());
  EXPECT_TRUE(f.backend->HasKey(kKeyIdA));
  const BackendSessionResult created =
      f.backend->CreateSession(SessionType::kTemporary);
  ASSERT_TRUE(created.Succeeded());
  f.backend->Update(
      created.session_id, Bytes(kLicence),
      [](const std::vector<KeyInformation>&) {},
      [](const OperationResult& result) { EXPECT_TRUE(result.Succeeded()); });
  f.backend->DestroySession(created.session_id);
  EXPECT_TRUE(f.backend->HasKey(kKeyIdA));

  ClearKeyBackend without_crypto(nullptr);
  auto again = ParseLocalClearKeys(entries);
  ASSERT_TRUE(again.ok());
  EXPECT_EQ(without_crypto.AddLocalKeys(*std::move(again)).code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_FALSE(without_crypto.HasKey(kKeyIdA));
}

namespace {

penumbra::EncodedSample EncryptedSample(const std::vector<uint8_t>& plain) {
  ToyCipher cipher(kLicenceKey);
  std::vector<uint8_t> bytes = plain;
  CtrEncryptRanges(cipher, kIv, bytes, {{8, 40}});
  penumbra::EncodedSample sample;
  sample.track_id = 2;
  sample.data = penumbra::SharedBytes::Adopt(std::move(bytes));
  sample.encryption = Info(penumbra::EncryptionScheme::kCenc,
                           {kIv.begin(), kIv.end()}, {{8, 40}});
  return sample;
}

}

TEST(LocalClearKeysTest, DecryptorReplacesTheSampleAndDropsItsEncryption) {
  const std::vector<std::string> entries = {std::string(kLocalKeyA)};
  const auto provider = std::make_shared<ToyProvider>();
  const EncodedSampleDecryptor decryptor =
      MakeLocalClearKeyDecryptor(entries, provider);
  ASSERT_NE(decryptor, nullptr);
  EXPECT_EQ(provider->created, 1);
  const std::vector<uint8_t> plain = Pattern(48);
  penumbra::EncodedSample sample = EncryptedSample(plain);
  const penumbra::SharedBytes encrypted = sample.data;
  ASSERT_TRUE(decryptor(sample).ok());
  EXPECT_FALSE(sample.encryption.has_value());
  EXPECT_TRUE(std::ranges::equal(sample.data.span(), plain));
  EXPECT_FALSE(std::ranges::equal(encrypted.span(), plain));

  penumbra::EncodedSample clear;
  clear.data = penumbra::SharedBytes::Copy(plain);
  ASSERT_TRUE(decryptor(clear).ok());
  EXPECT_TRUE(std::ranges::equal(clear.data.span(), plain));
}

TEST(LocalClearKeysTest, DecryptorFailuresLeaveTheSampleUntouched) {
  const std::vector<uint8_t> plain = Pattern(48);
  EXPECT_EQ(MakeLocalClearKeyDecryptor({}, std::make_shared<ToyProvider>()),
            nullptr);

  const std::vector<std::string> other = {
      "00112233445566778899aabbccddeeff:0102030405060708090a0b0c0d0e0f10"};
  const EncodedSampleDecryptor unknown =
      MakeLocalClearKeyDecryptor(other, std::make_shared<ToyProvider>());
  ASSERT_NE(unknown, nullptr);
  penumbra::EncodedSample sample = EncryptedSample(plain);
  const penumbra::SharedBytes encrypted = sample.data;
  EXPECT_EQ(unknown(sample).code(), absl::StatusCode::kNotFound);
  EXPECT_TRUE(sample.encryption.has_value());
  EXPECT_TRUE(std::ranges::equal(sample.data.span(), encrypted.span()));

  const std::vector<std::string> malformed = {"not-a-key"};
  const EncodedSampleDecryptor bad =
      MakeLocalClearKeyDecryptor(malformed, std::make_shared<ToyProvider>());
  ASSERT_NE(bad, nullptr);
  EXPECT_EQ(bad(sample).code(), absl::StatusCode::kInvalidArgument);
  EXPECT_TRUE(sample.encryption.has_value());

  const std::vector<std::string> entries = {std::string(kLocalKeyA)};
  const EncodedSampleDecryptor no_crypto =
      MakeLocalClearKeyDecryptor(entries, nullptr);
  ASSERT_NE(no_crypto, nullptr);
  EXPECT_EQ(no_crypto(sample).code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(std::ranges::equal(sample.data.span(), encrypted.span()));
}

}
