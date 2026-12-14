#include "penumbra/protocol/digest_hash.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace penumbra::protocol {
namespace {

constexpr std::array<uint32_t, 64> kMd5Constants = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a,
    0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
    0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
    0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
    0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
    0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
    0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
    0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
    0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};

constexpr std::array<int, 64> kMd5Shifts = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

constexpr std::array<uint32_t, 64> kSha256Constants = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

uint32_t RotateLeft(uint32_t value, int count) {
  return (value << count) | (value >> (32 - count));
}

uint32_t RotateRight(uint32_t value, int count) {
  return (value >> count) | (value << (32 - count));
}

std::vector<uint8_t> PadMessage(std::string_view data, bool big_endian_length) {
  std::vector<uint8_t> message(data.begin(), data.end());
  message.push_back(0x80);
  while (message.size() % 64 != 56) {
    message.push_back(0);
  }
  const uint64_t bit_length = static_cast<uint64_t>(data.size()) * 8;
  for (int i = 0; i < 8; ++i) {
    const int shift = big_endian_length ? (7 - i) * 8 : i * 8;
    message.push_back(static_cast<uint8_t>(bit_length >> shift));
  }
  return message;
}

std::string ToHex(const std::vector<uint8_t>& bytes) {
  constexpr std::string_view kDigits = "0123456789abcdef";
  std::string hex;
  hex.reserve(bytes.size() * 2);
  for (const uint8_t byte : bytes) {
    hex.push_back(kDigits[byte >> 4]);
    hex.push_back(kDigits[byte & 0x0F]);
  }
  return hex;
}

}

std::string Md5Hex(std::string_view data) {
  const std::vector<uint8_t> message = PadMessage(data, false);
  const std::span<const uint32_t> constants(kMd5Constants);
  const std::span<const int> shifts(kMd5Shifts);
  uint32_t a0 = 0x67452301;
  uint32_t b0 = 0xefcdab89;
  uint32_t c0 = 0x98badcfe;
  uint32_t d0 = 0x10325476;
  for (std::size_t offset = 0; offset < message.size(); offset += 64) {
    std::vector<uint32_t> words(16);
    for (std::size_t i = 0; i < 16; ++i) {
      const std::size_t base = offset + (i * 4);
      words[i] = static_cast<uint32_t>(message[base]) |
                 (static_cast<uint32_t>(message[base + 1]) << 8) |
                 (static_cast<uint32_t>(message[base + 2]) << 16) |
                 (static_cast<uint32_t>(message[base + 3]) << 24);
    }
    uint32_t a = a0;
    uint32_t b = b0;
    uint32_t c = c0;
    uint32_t d = d0;
    for (std::size_t i = 0; i < 64; ++i) {
      uint32_t f = 0;
      std::size_t g = 0;
      if (i < 16) {
        f = (b & c) | (~b & d);
        g = i;
      } else if (i < 32) {
        f = (d & b) | (~d & c);
        g = (5 * i + 1) % 16;
      } else if (i < 48) {
        f = b ^ c ^ d;
        g = (3 * i + 5) % 16;
      } else {
        f = c ^ (b | ~d);
        g = (7 * i) % 16;
      }
      f = f + a + constants[i] + words[g];
      a = d;
      d = c;
      c = b;
      b = b + RotateLeft(f, shifts[i]);
    }
    a0 += a;
    b0 += b;
    c0 += c;
    d0 += d;
  }
  std::vector<uint8_t> digest;
  for (const uint32_t word : {a0, b0, c0, d0}) {
    for (int i = 0; i < 4; ++i) {
      digest.push_back(static_cast<uint8_t>(word >> (i * 8)));
    }
  }
  return ToHex(digest);
}

std::string Sha256Hex(std::string_view data) {
  const std::vector<uint8_t> message = PadMessage(data, true);
  const std::span<const uint32_t> constants(kSha256Constants);
  std::vector<uint32_t> state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372,
                                 0xa54ff53a, 0x510e527f, 0x9b05688c,
                                 0x1f83d9ab, 0x5be0cd19};
  for (std::size_t offset = 0; offset < message.size(); offset += 64) {
    std::vector<uint32_t> words(64);
    for (std::size_t i = 0; i < 16; ++i) {
      const std::size_t base = offset + (i * 4);
      words[i] = (static_cast<uint32_t>(message[base]) << 24) |
                 (static_cast<uint32_t>(message[base + 1]) << 16) |
                 (static_cast<uint32_t>(message[base + 2]) << 8) |
                 static_cast<uint32_t>(message[base + 3]);
    }
    for (std::size_t i = 16; i < 64; ++i) {
      const uint32_t s0 = RotateRight(words[i - 15], 7) ^
                          RotateRight(words[i - 15], 18) ^ (words[i - 15] >> 3);
      const uint32_t s1 = RotateRight(words[i - 2], 17) ^
                          RotateRight(words[i - 2], 19) ^ (words[i - 2] >> 10);
      words[i] = words[i - 16] + s0 + words[i - 7] + s1;
    }
    std::vector<uint32_t> v = state;
    for (std::size_t i = 0; i < 64; ++i) {
      const uint32_t s1 =
          RotateRight(v[4], 6) ^ RotateRight(v[4], 11) ^ RotateRight(v[4], 25);
      const uint32_t choice = (v[4] & v[5]) ^ (~v[4] & v[6]);
      const uint32_t temp1 = v[7] + s1 + choice + constants[i] + words[i];
      const uint32_t s0 =
          RotateRight(v[0], 2) ^ RotateRight(v[0], 13) ^ RotateRight(v[0], 22);
      const uint32_t majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
      const uint32_t temp2 = s0 + majority;
      v[7] = v[6];
      v[6] = v[5];
      v[5] = v[4];
      v[4] = v[3] + temp1;
      v[3] = v[2];
      v[2] = v[1];
      v[1] = v[0];
      v[0] = temp1 + temp2;
    }
    for (std::size_t i = 0; i < 8; ++i) {
      state[i] += v[i];
    }
  }
  std::vector<uint8_t> digest;
  for (const uint32_t word : state) {
    for (int i = 3; i >= 0; --i) {
      digest.push_back(static_cast<uint8_t>(word >> (i * 8)));
    }
  }
  return ToHex(digest);
}

}
