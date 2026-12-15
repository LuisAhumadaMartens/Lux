#include "umbra/drm/hls_sample_aes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/crypto_provider.h"

namespace umbra::drm {
namespace {

using Block = std::array<uint8_t, 16>;

constexpr Block kKey = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                        0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
constexpr Block kIv = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                       0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};

uint8_t Xor(uint8_t left, uint8_t right) {
  return static_cast<uint8_t>(left ^ right);
}

class ToyCipher final : public penumbra::Aes128Cipher {
 public:
  [[nodiscard]] static Block Encrypt(Block block) {
    std::ranges::transform(block, kKey, block.begin(),
                           [](uint8_t byte, uint8_t key) {
                             return static_cast<uint8_t>((byte ^ key) + 1);
                           });
    return block;
  }

  [[nodiscard]] static Block DecryptBlock(Block block) {
    std::ranges::transform(block, kKey, block.begin(),
                           [](uint8_t byte, uint8_t key) {
                             return static_cast<uint8_t>((byte - 1) ^ key);
                           });
    return block;
  }

  bool DecryptCtr([[maybe_unused]] std::span<const uint8_t> counter,
                  [[maybe_unused]] std::span<const uint8_t> input,
                  [[maybe_unused]] std::span<uint8_t> output) override {
    return false;
  }

  bool DecryptCbc(std::span<const uint8_t> iv, std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    ++calls;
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

  static void EncryptBlocks(std::span<uint8_t> bytes,
                            const std::vector<size_t>& offsets) {
    Block previous = kIv;
    for (const size_t offset : offsets) {
      Block plain{};
      std::ranges::transform(bytes.subspan(offset, 16), previous, plain.begin(),
                             Xor);
      previous = Encrypt(plain);
      std::ranges::copy(previous, bytes.subspan(offset).begin());
    }
  }

  bool fail = false;
  int calls = 0;
};

std::vector<uint8_t> Pattern(size_t size, uint8_t seed) {
  std::vector<uint8_t> bytes(size);
  for (size_t index = 0; index < size; ++index) {
    bytes[index] = static_cast<uint8_t>((index * 29) + seed);
  }
  return bytes;
}

std::vector<uint8_t> AddEmulationPrevention(std::span<const uint8_t> nal) {
  std::vector<uint8_t> escaped;
  size_t zeros = 0;
  for (const uint8_t byte : nal) {
    if (zeros >= 2 && byte <= 3) {
      escaped.push_back(3);
      zeros = 0;
    }
    escaped.push_back(byte);
    zeros = byte == 0 ? zeros + 1 : 0;
  }
  return escaped;
}

std::vector<size_t> NalBlocks(size_t size) {
  std::vector<size_t> blocks;
  size_t position = 32;
  while (position < size) {
    if (size - position > 16) {
      blocks.push_back(position);
      position += 16;
    }
    position += std::min<size_t>(144, size - position);
  }
  return blocks;
}

std::vector<uint8_t> EncryptNal(std::vector<uint8_t> nal) {
  ToyCipher::EncryptBlocks(nal, NalBlocks(nal.size()));
  return AddEmulationPrevention(nal);
}

void Append(std::vector<uint8_t>& out, std::span<const uint8_t> bytes) {
  out.insert(out.end(), bytes.begin(), bytes.end());
}

std::vector<uint8_t> AdtsFrame(size_t payload, uint8_t seed, bool crc) {
  const size_t header = crc ? 9 : 7;
  const size_t length = header + payload;
  std::vector<uint8_t> frame = {
      0xff,
      static_cast<uint8_t>(crc ? 0xf0 : 0xf1),
      0x50,
      static_cast<uint8_t>(0x80 | ((length >> 11) & 0x03)),
      static_cast<uint8_t>((length >> 3) & 0xff),
      static_cast<uint8_t>(((length & 0x07) << 5) | 0x1f),
      0xfc};
  if (crc) {
    frame.push_back(0x12);
    frame.push_back(0x34);
  }
  Append(frame, Pattern(payload, seed));
  return frame;
}

std::vector<size_t> AudioBlocks(size_t frame_start, size_t clear,
                                size_t frame_size) {
  std::vector<size_t> blocks;
  for (size_t offset = clear; offset + 16 <= frame_size; offset += 16) {
    blocks.push_back(frame_start + offset);
  }
  return blocks;
}

std::vector<uint8_t> Ac3Frame(uint8_t seed) {
  std::vector<uint8_t> frame = {0x0b, 0x77, 0x00, 0x00, 0x00, 0x40};
  Append(frame, Pattern(128 - frame.size(), seed));
  return frame;
}

std::vector<uint8_t> Eac3Frame(uint8_t seed) {
  std::vector<uint8_t> frame = {0x0b, 0x77, 0x00, 0x1f, 0x30, 0x80};
  Append(frame, Pattern(64 - frame.size(), seed));
  return frame;
}

TEST(HlsSampleAesTest, DecryptsH264SliceNalUnitsOnly) {
  ToyCipher cipher;
  const std::vector<uint8_t> sps = {0x67, 0x64, 0x00, 0x1f, 0xac, 0xd9};
  std::vector<uint8_t> idr = Pattern(400, 3);
  idr[0] = 0x65;
  idr[40] = 0x00;
  idr[41] = 0x00;
  idr[42] = 0x03;
  idr[43] = 0x01;
  std::vector<uint8_t> short_slice = Pattern(48, 9);
  short_slice[0] = 0x41;
  std::vector<uint8_t> clear;
  std::vector<uint8_t> encrypted;
  for (const auto& [nal, protect] :
       std::vector<std::pair<std::vector<uint8_t>, bool>>{
           {sps, false}, {idr, true}, {short_slice, false}}) {
    const std::vector<uint8_t> start = {0x00, 0x00, 0x00, 0x01};
    Append(clear, start);
    Append(clear, protect ? AddEmulationPrevention(nal) : nal);
    Append(encrypted, start);
    Append(encrypted, protect ? EncryptNal(nal) : nal);
  }
  ASSERT_NE(clear, encrypted);

  absl::StatusOr<std::vector<uint8_t>> decrypted =
      DecryptHlsSampleAes(HlsSampleAesCodec::kH264, cipher, kIv, encrypted);

  ASSERT_TRUE(decrypted.ok()) << decrypted.status();
  EXPECT_EQ(*decrypted, clear);
}

TEST(HlsSampleAesTest, ResetsTheIvForEachNalUnit) {
  ToyCipher cipher;
  std::vector<uint8_t> first = Pattern(300, 1);
  first[0] = 0x41;
  std::vector<uint8_t> second = Pattern(220, 2);
  second[0] = 0x41;
  std::vector<uint8_t> clear = {0x00, 0x00, 0x01};
  Append(clear, AddEmulationPrevention(first));
  Append(clear, std::vector<uint8_t>{0x00, 0x00, 0x01});
  Append(clear, AddEmulationPrevention(second));
  std::vector<uint8_t> encrypted = {0x00, 0x00, 0x01};
  Append(encrypted, EncryptNal(first));
  Append(encrypted, std::vector<uint8_t>{0x00, 0x00, 0x01});
  Append(encrypted, EncryptNal(second));

  absl::StatusOr<std::vector<uint8_t>> decrypted =
      DecryptHlsSampleAes(HlsSampleAesCodec::kH264, cipher, kIv, encrypted);

  ASSERT_TRUE(decrypted.ok()) << decrypted.status();
  EXPECT_EQ(*decrypted, clear);
  EXPECT_EQ(cipher.calls, 2);
}

TEST(HlsSampleAesTest, DecryptsAdtsFramesWithAClearLeader) {
  ToyCipher cipher;
  std::vector<uint8_t> clear;
  Append(clear, AdtsFrame(16 + 40, 4, false));
  const size_t second = clear.size();
  Append(clear, AdtsFrame(16 + 32, 5, true));
  const size_t third = clear.size();
  Append(clear, AdtsFrame(12, 6, false));
  std::vector<uint8_t> encrypted = clear;
  ToyCipher::EncryptBlocks(encrypted, AudioBlocks(0, 7 + 16, second));
  ToyCipher::EncryptBlocks(encrypted,
                           AudioBlocks(second, 9 + 16, third - second));
  ASSERT_NE(clear, encrypted);

  absl::StatusOr<std::vector<uint8_t>> decrypted =
      DecryptHlsSampleAes(HlsSampleAesCodec::kAac, cipher, kIv, encrypted);

  ASSERT_TRUE(decrypted.ok()) << decrypted.status();
  EXPECT_EQ(*decrypted, clear);
}

TEST(HlsSampleAesTest, DecryptsAc3SyncFramesSeparately) {
  ToyCipher cipher;
  std::vector<uint8_t> clear = Ac3Frame(7);
  Append(clear, Ac3Frame(8));
  std::vector<uint8_t> encrypted = clear;
  ToyCipher::EncryptBlocks(encrypted, AudioBlocks(0, 16, 128));
  ToyCipher::EncryptBlocks(encrypted, AudioBlocks(128, 16, 128));

  absl::StatusOr<std::vector<uint8_t>> decrypted =
      DecryptHlsSampleAes(HlsSampleAesCodec::kAc3, cipher, kIv, encrypted);

  ASSERT_TRUE(decrypted.ok()) << decrypted.status();
  EXPECT_EQ(*decrypted, clear);
}

TEST(HlsSampleAesTest, ChainsEac3SyncFramesWithinAnAudioFrame) {
  ToyCipher cipher;
  std::vector<uint8_t> clear = Eac3Frame(10);
  Append(clear, Eac3Frame(11));
  std::vector<size_t> offsets = AudioBlocks(0, 16, 64);
  const std::vector<size_t> next = AudioBlocks(64, 16, 64);
  offsets.insert(offsets.end(), next.begin(), next.end());
  std::vector<uint8_t> encrypted = clear;
  ToyCipher::EncryptBlocks(encrypted, offsets);

  absl::StatusOr<std::vector<uint8_t>> decrypted =
      DecryptHlsSampleAes(HlsSampleAesCodec::kEac3, cipher, kIv, encrypted);

  ASSERT_TRUE(decrypted.ok()) << decrypted.status();
  EXPECT_EQ(*decrypted, clear);
}

TEST(HlsSampleAesTest, ParsesAc3FrameSizesForEachSampleRate) {
  ToyCipher cipher;
  for (const auto& [code, bytes] : std::vector<std::pair<uint8_t, size_t>>{
           {0x00, 128}, {0x41, 140}, {0x80, 192}, {0x25, 2560}}) {
    std::vector<uint8_t> frame = {0x0b, 0x77, 0x00, 0x00, code, 0x40};
    Append(frame, Pattern(bytes - frame.size(), 1));
    const absl::StatusOr<std::vector<uint8_t>> decrypted =
        DecryptHlsSampleAes(HlsSampleAesCodec::kAc3, cipher, kIv, frame);
    EXPECT_TRUE(decrypted.ok()) << int{code} << " " << decrypted.status();
    frame.pop_back();
    EXPECT_FALSE(
        DecryptHlsSampleAes(HlsSampleAesCodec::kAc3, cipher, kIv, frame).ok())
        << int{code};
  }
}

TEST(HlsSampleAesTest, RejectsMalformedInput) {
  ToyCipher cipher;
  const std::vector<uint8_t> nal = {0x65, 0x88, 0x84};
  EXPECT_EQ(DecryptHlsSampleAes(HlsSampleAesCodec::kH264, cipher, kIv, nal)
                .status()
                .code(),
            absl::StatusCode::kDataLoss);
  std::vector<uint8_t> frame = AdtsFrame(40, 1, false);
  frame.resize(frame.size() - 1);
  EXPECT_EQ(DecryptHlsSampleAes(HlsSampleAesCodec::kAac, cipher, kIv, frame)
                .status()
                .code(),
            absl::StatusCode::kDataLoss);
  EXPECT_EQ(DecryptHlsSampleAes(HlsSampleAesCodec::kAac, cipher,
                                std::span<const uint8_t>(kIv).first(8),
                                AdtsFrame(40, 1, false))
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  cipher.fail = true;
  EXPECT_EQ(DecryptHlsSampleAes(HlsSampleAesCodec::kAac, cipher, kIv,
                                AdtsFrame(40, 1, false))
                .status()
                .code(),
            absl::StatusCode::kInternal);
}

TEST(HlsSampleAesTest, LeavesEmptyPayloadsAlone) {
  ToyCipher cipher;
  absl::StatusOr<std::vector<uint8_t>> decrypted =
      DecryptHlsSampleAes(HlsSampleAesCodec::kH264, cipher, kIv, {});
  ASSERT_TRUE(decrypted.ok());
  EXPECT_TRUE(decrypted->empty());
}

}
}
