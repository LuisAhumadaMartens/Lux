#include "umbra/drm/hls_sample_aes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/drm/sample_decryption.h"

namespace umbra::drm {
namespace {

constexpr size_t kBlockBytes = 16;
constexpr size_t kIvBytes = 16;
constexpr size_t kNalClearBytes = 32;
constexpr size_t kNalMinimumEncryptedBytes = 48;
constexpr size_t kNalSkipBytes = 144;
constexpr size_t kAudioLeaderBytes = 16;
constexpr size_t kAdtsHeaderBytes = 7;
constexpr size_t kAdtsCrcBytes = 2;
constexpr size_t kAc3HeaderBytes = 6;
constexpr uint8_t kEac3MinimumBsid = 11;
constexpr uint8_t kEac3MaximumBsid = 16;
constexpr uint8_t kAc3MaximumBsid = 10;
constexpr size_t kAc3FrameSizeCodes = 38;
constexpr std::array<uint16_t, kAc3FrameSizeCodes / 2> kAc3BitRates = {
    32,  40,  48,  56,  64,  80,  96,  112, 128, 160,
    192, 224, 256, 320, 384, 448, 512, 576, 640};

absl::Status Corrupt(std::string_view message) {
  return absl::DataLossError(message);
}

bool IsStartCode(std::span<const uint8_t> data, size_t at, size_t& length) {
  if (at + 3 <= data.size() && data[at] == 0 && data[at + 1] == 0) {
    if (data[at + 2] == 1) {
      length = 3;
      return true;
    }
    if (at + 4 <= data.size() && data[at + 2] == 0 && data[at + 3] == 1) {
      length = 4;
      return true;
    }
  }
  return false;
}

std::vector<uint8_t> RemoveEmulationPrevention(std::span<const uint8_t> nal) {
  std::vector<uint8_t> unescaped;
  unescaped.reserve(nal.size());
  size_t zeros = 0;
  for (const uint8_t byte : nal) {
    if (zeros >= 2 && byte == 3) {
      zeros = 0;
      continue;
    }
    zeros = byte == 0 ? zeros + 1 : 0;
    unescaped.push_back(byte);
  }
  return unescaped;
}

std::vector<uint8_t> AddEmulationPrevention(std::span<const uint8_t> rbsp) {
  std::vector<uint8_t> escaped;
  escaped.reserve(rbsp.size() + (rbsp.size() / 64));
  size_t zeros = 0;
  for (const uint8_t byte : rbsp) {
    if (zeros >= 2 && byte <= 3) {
      escaped.push_back(3);
      zeros = 0;
    }
    escaped.push_back(byte);
    zeros = byte == 0 ? zeros + 1 : 0;
  }
  return escaped;
}

bool DecryptBlocks(penumbra::Aes128Cipher& cipher, std::span<const uint8_t> iv,
                   std::span<uint8_t> bytes, const std::vector<size_t>& at) {
  if (at.empty()) {
    return true;
  }
  std::vector<uint8_t> gathered;
  gathered.reserve(at.size() * kBlockBytes);
  for (const size_t offset : at) {
    const auto block = bytes.subspan(offset, kBlockBytes);
    gathered.insert(gathered.end(), block.begin(), block.end());
  }
  if (!cipher.DecryptCbc(iv, gathered, gathered)) {
    SecureZero(gathered);
    return false;
  }
  for (size_t index = 0; index < at.size(); ++index) {
    std::ranges::copy(std::span<const uint8_t>(gathered).subspan(
                          index * kBlockBytes, kBlockBytes),
                      bytes.subspan(at[index]).begin());
  }
  SecureZero(gathered);
  return true;
}

absl::Status DecryptNal(penumbra::Aes128Cipher& cipher,
                        std::span<const uint8_t> iv,
                        std::span<const uint8_t> nal,
                        std::vector<uint8_t>& output) {
  const uint8_t type = nal.empty() ? 0 : nal[0] & 0x1f;
  if ((type != 1 && type != 5) || nal.size() <= kNalMinimumEncryptedBytes) {
    output.insert(output.end(), nal.begin(), nal.end());
    return absl::OkStatus();
  }
  std::vector<uint8_t> unescaped = RemoveEmulationPrevention(nal);
  std::vector<size_t> blocks;
  size_t position = kNalClearBytes;
  while (position < unescaped.size()) {
    if (unescaped.size() - position > kBlockBytes) {
      blocks.push_back(position);
      position += kBlockBytes;
    }
    position += std::min(kNalSkipBytes, unescaped.size() - position);
  }
  if (!DecryptBlocks(cipher, iv, unescaped, blocks)) {
    SecureZero(unescaped);
    return absl::InternalError("AES decryption failed");
  }
  std::vector<uint8_t> escaped = AddEmulationPrevention(unescaped);
  SecureZero(unescaped);
  output.insert(output.end(), escaped.begin(), escaped.end());
  SecureZero(escaped);
  return absl::OkStatus();
}

absl::StatusOr<std::vector<uint8_t>> DecryptH264(
    penumbra::Aes128Cipher& cipher, std::span<const uint8_t> iv,
    std::span<const uint8_t> payload) {
  size_t start_length = 0;
  if (!IsStartCode(payload, 0, start_length)) {
    return Corrupt("SAMPLE-AES H.264 data does not start with a start code");
  }
  std::vector<uint8_t> output;
  output.reserve(payload.size());
  size_t start = 0;
  while (start < payload.size()) {
    IsStartCode(payload, start, start_length);
    const size_t body = start + start_length;
    size_t end = body;
    size_t next_length = 0;
    while (end < payload.size() && !IsStartCode(payload, end, next_length)) {
      ++end;
    }
    const std::span<const uint8_t> prefix =
        payload.subspan(start, body - start);
    output.insert(output.end(), prefix.begin(), prefix.end());
    if (absl::Status status =
            DecryptNal(cipher, iv, payload.subspan(body, end - body), output);
        !status.ok()) {
      SecureZero(output);
      return status;
    }
    start = end;
  }
  return output;
}

std::optional<size_t> AdtsFrameBytes(std::span<const uint8_t> data,
                                     size_t& header) {
  if (data.size() < kAdtsHeaderBytes || data[0] != 0xff ||
      (data[1] & 0xf6) != 0xf0) {
    return std::nullopt;
  }
  header =
      (data[1] & 1) != 0 ? kAdtsHeaderBytes : kAdtsHeaderBytes + kAdtsCrcBytes;
  const size_t length = (static_cast<size_t>(data[3] & 0x03) << 11) |
                        (static_cast<size_t>(data[4]) << 3) |
                        (static_cast<size_t>(data[5]) >> 5);
  if (length < header) {
    return std::nullopt;
  }
  return length;
}

std::optional<size_t> Ac3FrameBytes(std::span<const uint8_t> data) {
  if (data.size() < kAc3HeaderBytes || data[0] != 0x0b || data[1] != 0x77) {
    return std::nullopt;
  }
  const uint8_t bsid = data[5] >> 3;
  if (bsid >= kEac3MinimumBsid && bsid <= kEac3MaximumBsid) {
    const size_t words =
        ((static_cast<size_t>(data[2] & 0x07) << 8) | data[3]) + 1;
    return words * 2;
  }
  if (bsid > kAc3MaximumBsid) {
    return std::nullopt;
  }
  const uint8_t sample_rate_code = data[4] >> 6;
  const uint8_t frame_size_code = data[4] & 0x3f;
  if (frame_size_code >= kAc3FrameSizeCodes) {
    return std::nullopt;
  }
  const size_t rate =
      std::span<const uint16_t>(kAc3BitRates)[frame_size_code / 2];
  switch (sample_rate_code) {
    case 0:
      return rate * 4;
    case 1:
      return ((rate * 1536000 / 705600) + (frame_size_code & 1)) * 2;
    case 2:
      return rate * 6;
    default:
      return std::nullopt;
  }
}

absl::StatusOr<std::vector<uint8_t>> DecryptAudio(
    HlsSampleAesCodec codec, penumbra::Aes128Cipher& cipher,
    std::span<const uint8_t> iv, std::span<const uint8_t> payload) {
  std::vector<uint8_t> output(payload.begin(), payload.end());
  const std::span<uint8_t> bytes(output);
  size_t position = 0;
  std::vector<size_t> chained;
  while (position < bytes.size()) {
    size_t header = 0;
    const auto remaining = std::span<const uint8_t>(bytes).subspan(position);
    const std::optional<size_t> frame = codec == HlsSampleAesCodec::kAac
                                            ? AdtsFrameBytes(remaining, header)
                                            : Ac3FrameBytes(remaining);
    if (!frame.has_value() || *frame > remaining.size()) {
      SecureZero(output);
      return Corrupt("SAMPLE-AES audio frame is malformed or truncated");
    }
    const size_t clear = header + kAudioLeaderBytes;
    std::vector<size_t> blocks;
    for (size_t offset = clear; *frame >= offset + kBlockBytes;
         offset += kBlockBytes) {
      blocks.push_back(position + offset);
    }
    bool decrypted = true;
    if (codec == HlsSampleAesCodec::kEac3) {
      chained.insert(chained.end(), blocks.begin(), blocks.end());
    } else {
      decrypted = DecryptBlocks(cipher, iv, bytes, blocks);
    }
    if (!decrypted) {
      SecureZero(output);
      return absl::InternalError("AES decryption failed");
    }
    position += *frame;
  }
  if (!DecryptBlocks(cipher, iv, bytes, chained)) {
    SecureZero(output);
    return absl::InternalError("AES decryption failed");
  }
  return output;
}

}

absl::StatusOr<std::vector<uint8_t>> DecryptHlsSampleAes(
    HlsSampleAesCodec codec, penumbra::Aes128Cipher& cipher,
    std::span<const uint8_t> iv, std::span<const uint8_t> payload) {
  if (iv.size() != kIvBytes) {
    return absl::InvalidArgumentError("SAMPLE-AES needs a 16-byte IV");
  }
  if (payload.empty()) {
    return std::vector<uint8_t>();
  }
  if (codec == HlsSampleAesCodec::kH264) {
    return DecryptH264(cipher, iv, payload);
  }
  return DecryptAudio(codec, cipher, iv, payload);
}

}
