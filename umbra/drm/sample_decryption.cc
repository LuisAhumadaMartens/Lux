#include "umbra/drm/sample_decryption.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encryption_info.h"

namespace umbra::drm {
namespace {

constexpr size_t kBlockSize = 16;

struct ByteRange {
  size_t offset = 0;
  size_t size = 0;
};

std::vector<ByteRange> ProtectedRanges(const penumbra::EncryptionInfo& info,
                                       size_t sample_size) {
  if (info.subsamples.empty()) {
    return {{.offset = 0, .size = sample_size}};
  }
  std::vector<ByteRange> ranges;
  size_t offset = 0;
  for (const penumbra::SubsampleEntry& entry : info.subsamples) {
    offset += entry.clear_bytes;
    if (entry.encrypted_bytes > 0) {
      ranges.push_back({.offset = offset, .size = entry.encrypted_bytes});
    }
    offset += entry.encrypted_bytes;
  }
  return ranges;
}

std::vector<ByteRange> PatternBlocks(const ByteRange& range,
                                     const penumbra::EncryptionInfo& info) {
  const size_t crypt = info.pattern.has_value()
                           ? info.pattern->crypt_byte_block * kBlockSize
                           : 0;
  const size_t skip =
      info.pattern.has_value() ? info.pattern->skip_byte_block * kBlockSize : 0;
  const size_t whole = range.size - (range.size % kBlockSize);
  if (crypt == 0) {
    if (skip != 0 || whole == 0) {
      return {};
    }
    return {{.offset = range.offset, .size = whole}};
  }
  std::vector<ByteRange> blocks;
  for (size_t position = 0; position < whole; position += crypt + skip) {
    blocks.push_back({.offset = range.offset + position,
                      .size = std::min(crypt, whole - position)});
  }
  return blocks;
}

template <typename Decrypt>
bool DecryptRanges(std::span<uint8_t> sample,
                   const std::vector<ByteRange>& ranges, Decrypt decrypt) {
  if (ranges.empty()) {
    return true;
  }
  if (ranges.size() == 1) {
    return decrypt(sample.subspan(ranges[0].offset, ranges[0].size));
  }
  size_t total = 0;
  for (const ByteRange& range : ranges) {
    total += range.size;
  }
  std::vector<uint8_t> gathered;
  gathered.reserve(total);
  for (const ByteRange& range : ranges) {
    const auto part = sample.subspan(range.offset, range.size);
    gathered.insert(gathered.end(), part.begin(), part.end());
  }
  if (!decrypt(std::span<uint8_t>(gathered))) {
    SecureZero(gathered);
    return false;
  }
  size_t position = 0;
  for (const ByteRange& range : ranges) {
    std::ranges::copy(
        std::span<const uint8_t>(gathered).subspan(position, range.size),
        sample.subspan(range.offset).begin());
    position += range.size;
  }
  SecureZero(gathered);
  return true;
}

bool DecryptCenc(const penumbra::EncryptionInfo& info,
                 penumbra::Aes128Cipher& cipher, std::span<uint8_t> sample) {
  std::array<uint8_t, kBlockSize> counter{};
  std::ranges::copy(info.iv, counter.begin());
  return DecryptRanges(sample, ProtectedRanges(info, sample.size()),
                       [&cipher, &counter](std::span<uint8_t> bytes) {
                         return cipher.DecryptCtr(counter, bytes, bytes);
                       });
}

bool DecryptCbcs(const penumbra::EncryptionInfo& info,
                 penumbra::Aes128Cipher& cipher, std::span<uint8_t> sample) {
  for (const ByteRange& range : ProtectedRanges(info, sample.size())) {
    const bool decrypted =
        DecryptRanges(sample, PatternBlocks(range, info),
                      [&cipher, &info](std::span<uint8_t> bytes) {
                        return cipher.DecryptCbc(info.iv, bytes, bytes);
                      });
    if (!decrypted) {
      return false;
    }
  }
  return true;
}

}

void SecureZero(std::span<uint8_t> bytes) {
  const std::span<volatile uint8_t> view(bytes.data(), bytes.size());
  for (volatile uint8_t& byte : view) {
    byte = 0;
  }
}

absl::Status DecryptSample(const penumbra::EncryptionInfo& info,
                           penumbra::Aes128Cipher& cipher,
                           std::span<uint8_t> sample) {
  const penumbra::EncryptionCheck check =
      penumbra::ValidateEncryption(info, sample.size());
  if (check != penumbra::EncryptionCheck::kValid) {
    return absl::InvalidArgumentError(
        absl::StrCat("sample encryption is not usable: ", check));
  }
  const bool decrypted = info.scheme == penumbra::EncryptionScheme::kCbcs
                             ? DecryptCbcs(info, cipher, sample)
                             : DecryptCenc(info, cipher, sample);
  if (!decrypted) {
    return absl::InternalError("AES decryption failed");
  }
  return absl::OkStatus();
}

}
