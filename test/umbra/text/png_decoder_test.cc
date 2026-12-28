#include "umbra/text/png_decoder.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::text {
namespace {

std::vector<std::uint8_t> ReadFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_PNG_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::uint32_t Crc32(std::span<const std::uint8_t> bytes) {
  std::uint32_t value = 0xFFFFFFFFU;
  for (const std::uint8_t byte : bytes) {
    value ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      value = (value & 1U) != 0 ? 0xEDB88320U ^ (value >> 1) : value >> 1;
    }
  }
  return value ^ 0xFFFFFFFFU;
}

std::uint32_t Adler32(std::span<const std::uint8_t> bytes) {
  std::uint32_t low = 1;
  std::uint32_t high = 0;
  for (const std::uint8_t byte : bytes) {
    low = (low + byte) % 65521U;
    high = (high + low) % 65521U;
  }
  return (high << 16) | low;
}

void AppendBigEndian(std::uint32_t value, std::vector<std::uint8_t>* out) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    out->push_back(static_cast<std::uint8_t>(value >> shift));
  }
}

void AppendChunk(const std::string& type, const std::vector<std::uint8_t>& body,
                 std::vector<std::uint8_t>* out) {
  AppendBigEndian(static_cast<std::uint32_t>(body.size()), out);
  std::vector<std::uint8_t> checked(type.begin(), type.end());
  checked.insert(checked.end(), body.begin(), body.end());
  out->insert(out->end(), checked.begin(), checked.end());
  AppendBigEndian(Crc32(checked), out);
}

std::vector<std::uint8_t> StoredZlib(const std::vector<std::uint8_t>& raw) {
  std::vector<std::uint8_t> out{0x78, 0x01, 0x01};
  const auto length = static_cast<std::uint16_t>(raw.size());
  out.push_back(static_cast<std::uint8_t>(length & 0xFFU));
  out.push_back(static_cast<std::uint8_t>(length >> 8));
  out.push_back(static_cast<std::uint8_t>(~length & 0xFFU));
  out.push_back(static_cast<std::uint8_t>((~length >> 8) & 0xFFU));
  out.insert(out.end(), raw.begin(), raw.end());
  AppendBigEndian(Adler32(raw), &out);
  return out;
}

struct Spec {
  std::uint32_t width = 2;
  std::uint32_t height = 1;
  std::uint8_t depth = 8;
  std::uint8_t colour_type = 2;
  std::uint8_t interlace = 0;
  std::vector<std::uint8_t> raw;
  std::vector<std::uint8_t> palette;
  std::vector<std::uint8_t> extra_chunk;
  std::string extra_type;
  std::vector<std::uint8_t> zlib;
};

std::vector<std::uint8_t> Build(const Spec& spec) {
  std::vector<std::uint8_t> out{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  std::vector<std::uint8_t> header;
  AppendBigEndian(spec.width, &header);
  AppendBigEndian(spec.height, &header);
  header.insert(header.end(),
                {spec.depth, spec.colour_type, 0, 0, spec.interlace});
  AppendChunk("IHDR", header, &out);
  if (!spec.palette.empty()) {
    AppendChunk("PLTE", spec.palette, &out);
  }
  if (!spec.extra_type.empty()) {
    AppendChunk(spec.extra_type, spec.extra_chunk, &out);
  }
  AppendChunk("IDAT", spec.zlib.empty() ? StoredZlib(spec.raw) : spec.zlib,
              &out);
  AppendChunk("IEND", {}, &out);
  return out;
}

struct FixtureCase {
  std::string name;
  std::uint32_t width;
  std::uint32_t height;
};

class PngFixtureTest : public testing::TestWithParam<FixtureCase> {};

TEST_P(PngFixtureTest, DecodesToTheIndependentlyEncodedPixels) {
  const auto png = ReadFixture(GetParam().name + ".png");
  const auto expected = ReadFixture(GetParam().name + ".rgba");
  ASSERT_FALSE(png.empty());
  const auto image = DecodePng(png);
  ASSERT_TRUE(image.ok()) << image.status();
  EXPECT_EQ(image->width, GetParam().width);
  EXPECT_EQ(image->height, GetParam().height);
  EXPECT_EQ(image->rgba, expected);
}

TEST_P(PngFixtureTest, RejectsEveryTruncation) {
  const auto png = ReadFixture(GetParam().name + ".png");
  for (std::size_t length = 0; length < png.size(); ++length) {
    EXPECT_FALSE(DecodePng(std::span(png).first(length)).ok()) << length;
  }
}

INSTANTIATE_TEST_SUITE_P(
    Fixtures, PngFixtureTest,
    testing::Values(
        FixtureCase{"rgba8_dynamic", 32, 24},
        FixtureCase{"rgba8_fixed", 32, 24},
        FixtureCase{"rgb8_interlaced", 19, 13}, FixtureCase{"rgba16", 9, 7},
        FixtureCase{"grey1", 13, 5}, FixtureCase{"grey2_keyed", 11, 6},
        FixtureCase{"grey4_interlaced", 17, 11},
        FixtureCase{"grey8_alpha", 10, 8}, FixtureCase{"rgb16_keyed", 6, 4},
        FixtureCase{"palette4_transparent", 15, 9},
        FixtureCase{"palette1", 16, 4},
        FixtureCase{"palette8_interlaced", 20, 20},
        FixtureCase{"one_pixel", 1, 1}, FixtureCase{"w3c_altText1", 160, 120},
        FixtureCase{"w3c_aspectRatio3", 160, 120},
        FixtureCase{"w3c_aspectRatio4", 160, 90},
        FixtureCase{"w3c_aspectRatio6", 160, 120}),
    [](const testing::TestParamInfo<FixtureCase>& info) {
      return info.param.name;
    });

TEST(PngDecoderTest, DecodesStoredBlocksWithEachFilter) {
  Spec spec;
  spec.width = 2;
  spec.height = 5;
  spec.raw = {0, 10, 20, 30, 40, 50, 60, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1,
              1, 1,  1,  3,  2,  2,  2,  2, 2, 2, 4, 3, 3, 3, 3, 3, 3};
  const auto image = DecodePng(Build(spec));
  ASSERT_TRUE(image.ok()) << image.status();
  const std::vector<std::uint8_t> expected{
      10, 20,  30, 255, 40, 50,  60, 255, 1, 1,   1, 255, 2, 2,
      2,  255, 2,  2,   2,  255, 3,  3,   3, 255, 3, 3,   3, 255,
      5,  5,   5,  255, 6,  6,   6,  255, 9, 9,   9, 255};
  EXPECT_EQ(image->rgba, expected);
}

TEST(PngDecoderTest, RejectsBadSignatureAndEmptyInput) {
  EXPECT_FALSE(DecodePng({}).ok());
  auto png = ReadFixture("one_pixel.png");
  png[1] = 'X';
  EXPECT_FALSE(DecodePng(png).ok());
}

TEST(PngDecoderTest, RejectsChecksumMismatches) {
  auto png = ReadFixture("rgba8_dynamic.png");
  auto corrupt_chunk = png;
  corrupt_chunk[corrupt_chunk.size() / 2] ^= 0x40;
  EXPECT_FALSE(DecodePng(corrupt_chunk).ok());

  Spec spec;
  spec.width = 1;
  spec.raw = {0, 1, 2, 3};
  auto zlib = StoredZlib(spec.raw);
  zlib.back() ^= 1;
  spec.zlib = zlib;
  EXPECT_FALSE(DecodePng(Build(spec)).ok());
}

TEST(PngDecoderTest, EnforcesDimensionLimits) {
  const auto png = ReadFixture("rgba8_dynamic.png");
  EXPECT_FALSE(
      DecodePng(png, {.max_width = 31, .max_height = 24, .max_pixels = 100000})
          .ok());
  EXPECT_FALSE(
      DecodePng(png, {.max_width = 32, .max_height = 23, .max_pixels = 100000})
          .ok());
  EXPECT_FALSE(
      DecodePng(png, {.max_width = 32, .max_height = 24, .max_pixels = 767})
          .ok());
  EXPECT_TRUE(
      DecodePng(png, {.max_width = 32, .max_height = 24, .max_pixels = 768})
          .ok());
}

TEST(PngDecoderTest, RejectsInconsistentStructure) {
  Spec spec;
  spec.width = 1;
  spec.raw = {0, 1, 2, 3};
  ASSERT_TRUE(DecodePng(Build(spec)).ok());

  Spec bad_filter = spec;
  bad_filter.raw = {9, 1, 2, 3};
  EXPECT_FALSE(DecodePng(Build(bad_filter)).ok());

  Spec short_data = spec;
  short_data.raw = {0, 1, 2};
  EXPECT_FALSE(DecodePng(Build(short_data)).ok());

  Spec long_data = spec;
  long_data.raw = {0, 1, 2, 3, 0};
  EXPECT_FALSE(DecodePng(Build(long_data)).ok());

  Spec bad_depth = spec;
  bad_depth.depth = 4;
  EXPECT_FALSE(DecodePng(Build(bad_depth)).ok());

  Spec zero_width = spec;
  zero_width.width = 0;
  EXPECT_FALSE(DecodePng(Build(zero_width)).ok());

  Spec critical = spec;
  critical.extra_type = "ABCD";
  EXPECT_FALSE(DecodePng(Build(critical)).ok());

  Spec ancillary = spec;
  ancillary.extra_type = "abCD";
  EXPECT_TRUE(DecodePng(Build(ancillary)).ok());

  Spec missing_palette = spec;
  missing_palette.colour_type = 3;
  missing_palette.raw = {0, 0};
  EXPECT_FALSE(DecodePng(Build(missing_palette)).ok());

  Spec out_of_range = missing_palette;
  out_of_range.palette = {1, 2, 3};
  out_of_range.raw = {0, 1};
  EXPECT_FALSE(DecodePng(Build(out_of_range)).ok());
  out_of_range.raw = {0, 0};
  EXPECT_TRUE(DecodePng(Build(out_of_range)).ok());
}

TEST(PngDecoderTest, RejectsMissingHeaderAndData) {
  std::vector<std::uint8_t> out{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  AppendChunk("IEND", {}, &out);
  EXPECT_FALSE(DecodePng(out).ok());

  Spec spec;
  spec.width = 1;
  spec.raw = {0, 1, 2, 3};
  auto png = Build(spec);
  const std::size_t idat = 8 + 25;
  png.erase(png.begin() + static_cast<std::ptrdiff_t>(idat), png.end() - 12);
  EXPECT_FALSE(DecodePng(png).ok());
}

TEST(PngDecoderTest, SurvivesDeterministicMutation) {
  const auto original = ReadFixture("rgba8_dynamic.png");
  std::uint32_t state = 12345;
  const auto next = [&state] {
    state = (state * 1664525U) + 1013904223U;
    return state >> 8;
  };
  for (int round = 0; round < 3000; ++round) {
    auto mutated = original;
    const int flips = 1 + static_cast<int>(next() % 3);
    for (int flip = 0; flip < flips; ++flip) {
      mutated[next() % mutated.size()] ^=
          static_cast<std::uint8_t>(1U << (next() % 8));
    }
    static_cast<void>(DecodePng(mutated));
  }
}

TEST(PngDecoderTest, SurvivesMutationsWithValidChecksums) {
  const auto original = ReadFixture("rgba8_dynamic.png");
  std::vector<std::uint8_t> zlib;
  std::size_t position = 8;
  while (position + 12 <= original.size()) {
    const std::size_t length =
        (static_cast<std::size_t>(original[position]) << 24) |
        (static_cast<std::size_t>(original[position + 1]) << 16) |
        (static_cast<std::size_t>(original[position + 2]) << 8) |
        original[position + 3];
    if (std::string(
            original.begin() + static_cast<std::ptrdiff_t>(position + 4),
            original.begin() + static_cast<std::ptrdiff_t>(position + 8)) ==
        "IDAT") {
      zlib.insert(zlib.end(),
                  original.begin() + static_cast<std::ptrdiff_t>(position + 8),
                  original.begin() +
                      static_cast<std::ptrdiff_t>(position + 8 + length));
    }
    position += 12 + length;
  }
  ASSERT_GT(zlib.size(), 2U);
  std::uint32_t state = 99;
  const auto next = [&state] {
    state = (state * 1664525U) + 1013904223U;
    return state >> 8;
  };
  Spec spec;
  spec.width = 32;
  spec.height = 24;
  spec.colour_type = 6;
  for (int round = 0; round < 3000; ++round) {
    auto mutated = zlib;
    mutated.at(2 + (next() % (mutated.size() - 2))) ^=
        static_cast<std::uint8_t>(1U << (next() % 8));
    spec.zlib = mutated;
    static_cast<void>(DecodePng(Build(spec)));
  }
}

}
}
