#include "penumbra/interface/subtitle_charset.h"

#include <optional>
#include <string>
#include <string_view>

#include "gtest/gtest.h"
#include "penumbra/subtitle_charset/platform_converter.h"

namespace penumbra {
namespace {

std::optional<std::string> DecodeSubtitleCharset(SubtitleCharset charset,
                                                 std::string_view bytes) {
  return CreatePlatformSubtitleCharsetConverter()->Decode(charset, bytes);
}

TEST(SubtitleCharsetTest, ConvertsEmptyInputAndPreservesInteriorNul) {
  for (const SubtitleCharset encoding :
       {SubtitleCharset::kShiftJis, SubtitleCharset::kGb18030}) {
    SCOPED_TRACE(static_cast<int>(encoding));
    EXPECT_EQ(DecodeSubtitleCharset(encoding, ""), "");
    const std::string_view input("A\0B", 3);
    EXPECT_EQ(DecodeSubtitleCharset(encoding, input), input);
  }
}

TEST(SubtitleCharsetTest,
     ConvertsSingleByteKanaAndEncodedReplacementCharacter) {
  EXPECT_EQ(DecodeSubtitleCharset(SubtitleCharset::kShiftJis, "\xb1\xb2\xb3"),
            "ｱｲｳ");
  EXPECT_EQ(
      DecodeSubtitleCharset(SubtitleCharset::kGb18030, "\x84\x31\xa4\x37"),
      "\xef\xbf\xbd");
}

TEST(SubtitleCharsetTest, RejectsIllegalTrailsAndUnassignedSequences) {
  for (const SubtitleCharset encoding :
       {SubtitleCharset::kShiftJis, SubtitleCharset::kGb18030}) {
    SCOPED_TRACE(static_cast<int>(encoding));
    EXPECT_FALSE(DecodeSubtitleCharset(encoding, "\x81\x7f").has_value());
  }
  EXPECT_FALSE(DecodeSubtitleCharset(SubtitleCharset::kShiftJis, "\x81\xad")
                   .has_value());
  EXPECT_FALSE(
      DecodeSubtitleCharset(SubtitleCharset::kGb18030, "\x84\x31\xa5\x30")
          .has_value());
}

}
}
