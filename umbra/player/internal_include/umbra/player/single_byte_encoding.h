#ifndef UMBRA_PLAYER_SINGLE_BYTE_ENCODING_H_
#define UMBRA_PLAYER_SINGLE_BYTE_ENCODING_H_

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace umbra::player::internal {

enum class SingleByteClass : uint8_t {
  kUndefined = 0,
  kLowercase = 1,
  kUppercase = 2,
  kCaseless = 3,
  kSymbol = 4,
  kPunctuation = 5,
};

struct SingleByteEncoding {
  std::string_view name;
  std::array<char16_t, 128> code_points;
  std::array<uint8_t, 128> classes;
};

struct SingleByteDetection {
  const SingleByteEncoding* encoding = nullptr;
  double confidence = 0.0;
};

std::span<const SingleByteEncoding> SingleByteEncodings();

const SingleByteEncoding* FindSingleByteEncoding(std::string_view name);

std::string DecodeSingleByte(const SingleByteEncoding& encoding,
                             std::string_view bytes);

SingleByteDetection DetectSingleByteEncoding(
    std::string_view bytes, const SingleByteEncoding* preferred);

}

#endif
