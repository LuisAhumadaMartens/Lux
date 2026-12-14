#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"
#include "umbra/drm/clear_key.h"
#include "umbra/drm/drm.h"

namespace umbra::drm {
namespace {

using demux::test::Bytes;
using demux::test::RecordingOutput;

constexpr std::string_view kFixtureLicence =
    R"({"keys":[{"kty":"oct","kid":"p-YcNz4hkDPCEJH6YHvzuA",)"
    R"("k":"dqbGXF6nYgRr10mi5jLMuw"}],"type":"temporary"})";

Bytes ReadFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_DEMUX_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

struct Decrypted {
  std::vector<std::vector<uint8_t>> samples;
  size_t encrypted = 0;
  size_t with_protected_bytes = 0;
  size_t changed = 0;
};

bool HasProtectedBytes(const penumbra::EncryptionInfo& info) {
  if (info.subsamples.empty()) {
    return true;
  }
  return std::ranges::any_of(info.subsamples,
                             [](const penumbra::SubsampleEntry& entry) {
                               return entry.encrypted_bytes > 0;
                             });
}

class ClearKeyDecryptionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    backend_ = std::make_shared<ClearKeyBackend>(
        std::make_shared<penumbra::desktop::OpenSslCryptoProvider>());
    const BackendSessionResult created =
        backend_->CreateSession(SessionType::kTemporary);
    ASSERT_TRUE(created.Succeeded());
    const std::vector<uint8_t> licence(kFixtureLicence.begin(),
                                       kFixtureLicence.end());
    std::optional<OperationResult> result;
    backend_->Update(
        created.session_id, licence, [](const std::vector<KeyInformation>&) {},
        [&result](OperationResult value) { result = std::move(value); });
    ASSERT_TRUE(result.has_value() && result->Succeeded());
  }

  Decrypted DecryptFixture(const std::string& name) {
    RecordingOutput output;
    demux::Mp4Demuxer demuxer(output);
    const demux::test::DriveResult driven =
        demux::test::DriveBytes(demuxer, ReadFixture(name), size_t{1} << 20);
    EXPECT_TRUE(driven.status.ok()) << driven.status;
    Decrypted decrypted;
    for (const penumbra::EncodedSample& sample : output.samples) {
      std::vector<uint8_t> bytes(sample.data.span().begin(),
                                 sample.data.span().end());
      if (sample.encryption.has_value()) {
        ++decrypted.encrypted;
        if (HasProtectedBytes(*sample.encryption)) {
          ++decrypted.with_protected_bytes;
        }
        const absl::Status status =
            backend_->Decrypt(*sample.encryption, bytes);
        EXPECT_TRUE(status.ok()) << status;
        if (!std::ranges::equal(bytes, sample.data.span())) {
          ++decrypted.changed;
        }
      }
      decrypted.samples.push_back(std::move(bytes));
    }
    return decrypted;
  }

  std::shared_ptr<ClearKeyBackend> backend_;
};

bool IsLengthPrefixedAvc(std::span<const uint8_t> sample) {
  size_t offset = 0;
  size_t units = 0;
  while (offset < sample.size()) {
    if (sample.size() - offset < 5) {
      return false;
    }
    const size_t length =
        (size_t{sample[offset]} << 24) | (size_t{sample[offset + 1]} << 16) |
        (size_t{sample[offset + 2]} << 8) | size_t{sample[offset + 3]};
    offset += 4;
    if (length == 0 || length > sample.size() - offset) {
      return false;
    }
    const uint8_t header = sample[offset];
    const uint8_t type = header & 0x1f;
    if ((header & 0x80) != 0 || type == 0 || type > 23) {
      return false;
    }
    offset += length;
    ++units;
  }
  return units > 0;
}

TEST_F(ClearKeyDecryptionTest, CencAndCbcsDecryptToTheSameVideo) {
  const Decrypted cenc = DecryptFixture("cenc_video.mp4");
  const Decrypted cbcs = DecryptFixture("cbcs_video.mp4");
  ASSERT_FALSE(cenc.samples.empty());
  ASSERT_EQ(cenc.samples.size(), cbcs.samples.size());
  EXPECT_EQ(cenc.encrypted, cenc.samples.size());
  EXPECT_GT(cenc.with_protected_bytes, 0U);
  EXPECT_EQ(cenc.changed, cenc.with_protected_bytes);
  EXPECT_GT(cbcs.encrypted, 0U);
  EXPECT_LT(cbcs.encrypted, cbcs.samples.size());
  EXPECT_EQ(cbcs.changed, cbcs.with_protected_bytes);
  for (size_t index = 0; index < cenc.samples.size(); ++index) {
    EXPECT_EQ(cenc.samples[index], cbcs.samples[index]) << "sample " << index;
    EXPECT_TRUE(IsLengthPrefixedAvc(cenc.samples[index])) << "sample " << index;
  }
}

TEST_F(ClearKeyDecryptionTest, CbcsAudioDecryptsEveryEncryptedFrame) {
  const Decrypted audio = DecryptFixture("cbcs_audio.m4a");
  ASSERT_FALSE(audio.samples.empty());
  EXPECT_GT(audio.encrypted, 0U);
  EXPECT_EQ(audio.changed, audio.with_protected_bytes);
  for (const std::vector<uint8_t>& frame : audio.samples) {
    ASSERT_FALSE(frame.empty());
    EXPECT_LE(frame[0] >> 5, 1) << "first AAC syntax element";
  }
}

TEST_F(ClearKeyDecryptionTest, AnotherKeyIdHasNoKey) {
  RecordingOutput output;
  demux::Mp4Demuxer demuxer(output);
  ASSERT_TRUE(demux::test::DriveBytes(demuxer, ReadFixture("cenc_video.mp4"),
                                      size_t{1} << 20)
                  .status.ok());
  ASSERT_FALSE(output.samples.empty());
  penumbra::EncryptionInfo info = *output.samples.front().encryption;
  info.key_id[0] ^= 0xff;
  std::vector<uint8_t> bytes(output.samples.front().data.span().begin(),
                             output.samples.front().data.span().end());
  EXPECT_EQ(backend_->Decrypt(info, bytes).code(), absl::StatusCode::kNotFound);
}

}
}
