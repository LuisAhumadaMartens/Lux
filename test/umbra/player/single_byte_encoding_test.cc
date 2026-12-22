#include "umbra/player/single_byte_encoding.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "gtest/gtest.h"
#include "penumbra/subtitle_charset/platform_converter.h"
#include "umbra/player/multibyte_encoding.h"

namespace umbra::player::internal {
namespace {

std::string FromHex(std::string_view hex) {
  std::string bytes;
  for (size_t index = 0; index + 1U < hex.size(); index += 2U) {
    bytes.push_back(static_cast<char>(
        std::stoi(std::string(hex.substr(index, 2U)), nullptr, 16)));
  }
  return bytes;
}

bool IsStrictUtf8(std::string_view text) {
  size_t index = 0;
  while (index < text.size()) {
    const auto lead = static_cast<unsigned char>(text[index]);
    size_t length = 1;
    uint32_t code_point = lead;
    if (lead >= 0xc2U && lead <= 0xdfU) {
      length = 2;
      code_point = lead & 0x1fU;
    } else if (lead >= 0xe0U && lead <= 0xefU) {
      length = 3;
      code_point = lead & 0x0fU;
    } else if (lead >= 0x80U) {
      return false;
    }
    if (index + length > text.size()) {
      return false;
    }
    for (size_t offset = 1; offset < length; ++offset) {
      const auto next = static_cast<unsigned char>(text[index + offset]);
      if ((next & 0xc0U) != 0x80U) {
        return false;
      }
      code_point = (code_point << 6U) | (next & 0x3fU);
    }
    if ((length == 2 && code_point < 0x80U) ||
        (length == 3 && (code_point < 0x800U ||
                         (code_point >= 0xd800U && code_point <= 0xdfffU)))) {
      return false;
    }
    index += length;
  }
  return true;
}

struct Sample {
  std::string_view language;
  std::string_view encoding;
  std::string_view text;
  std::string_view hex;
};

const std::array<Sample, 18> kSamples = {{
    {.language = "polish",
     .encoding = "windows-1250",
     .text =
         "Zażółć gęślą jaźń. Chciałbym zobaczyć ten film jeszcze raz, ale nie "
         "dzisiaj.",
     .hex = "5a61bff3b3e62067ea9c6cb9206a619ff12e204368636961b362796d207a6f6261"
            "637a79e"
            "62074656e2066696c6d206a65737a637a652072617a2c20616c65206e696520647"
            "a697369"
            "616a2e"},
    {.language = "polish",
     .encoding = "iso-8859-2",
     .text =
         "Zażółć gęślą jaźń. Chciałbym zobaczyć ten film jeszcze raz, ale nie "
         "dzisiaj.",
     .hex = "5a61bff3b3e62067eab66cb1206a61bcf12e204368636961b362796d207a6f6261"
            "637a79e"
            "62074656e2066696c6d206a65737a637a652072617a2c20616c65206e696520647"
            "a697369"
            "616a2e"},
    {.language = "czech",
     .encoding = "windows-1250",
     .text =
         "Příliš žluťoučký kůň úpěl ďábelské ódy. Dobrý večer, jak se máte?",
     .hex = "50f8ed6c699a209e6c759d6f75e86bfd206bf9f220fa70ec6c20efe162656c736b"
            "e920f36"
            "4792e20446f6272fd207665e865722c206a616b207365206de174653f"},
    {.language = "czech",
     .encoding = "iso-8859-2",
     .text =
         "Příliš žluťoučký kůň úpěl ďábelské ódy. Dobrý večer, jak se máte?",
     .hex = "50f8ed6c69b920be6c75bb6f75e86bfd206bf9f220fa70ec6c20efe162656c736b"
            "e920f36"
            "4792e20446f6272fd207665e865722c206a616b207365206de174653f"},
    {.language = "russian",
     .encoding = "windows-1251",
     .text = "Съешь же ещё этих мягких французских булок, да выпей чаю. "
             "Привет, как "
             "дела?",
     .hex = "d1fae5f8fc20e6e520e5f9b820fdf2e8f520ecffe3eae8f520f4f0e0edf6f3e7f1"
            "eae8f52"
            "0e1f3ebeeea2c20e4e020e2fbefe5e920f7e0fe2e20cff0e8e2e5f22c20eae0ea2"
            "0e4e5eb"
            "e03f"},
    {.language = "russian",
     .encoding = "iso-8859-5",
     .text = "Съешь же ещё этих мягких французских булок, да выпей чаю. "
             "Привет, как "
             "дела?",
     .hex = "c1ead5e8ec20d6d520d5e9f120ede2d8e520dcefd3dad8e520e4e0d0dde6e3d7e1"
            "dad8e52"
            "0d1e3dbdeda2c20d4d020d2ebdfd5d920e7d0ee2e20bfe0d8d2d5e22c20dad0da2"
            "0d4d5db"
            "d03f"},
    {.language = "greek",
     .encoding = "windows-1253",
     .text = "Ξεσκεπάζω την ψυχοφθόρα βδελυγμία. Καλημέρα, τι κάνεις σήμερα;",
     .hex = "cee5f3eae5f0dce6f920f4e7ed20f8f5f7eff6e8fcf1e120e2e4e5ebf5e3ecdfe1"
            "2e20cae"
            "1ebe7ecddf1e12c20f4e920eadcede5e9f220f3deece5f1e13b"},
    {.language = "hebrew",
     .encoding = "windows-1255",
     .text = "אני לא יודע מה לעשות עכשיו, אבל אנחנו נמצא פתרון מחר בבוקר. תודה "
             "רבה לכל "
             "מי שעזר לנו.",
     .hex = "e0f0e920ece020e9e5e3f220eee420ecf2f9e5fa20f2ebf9e9e52c20e0e1ec20e0"
            "f0e7f0e"
            "520f0eef6e020f4faf8e5ef20eee7f820e1e1e5f7f82e20fae5e3e420f8e1e420e"
            "cebec20"
            "eee920f9f2e6f820ecf0e52e"},
    {.language = "turkish",
     .encoding = "windows-1254",
     .text = "Pijamalı hasta yağız şoföre çabucak güvendi. Bugün hava çok "
             "güzel, değil "
             "mi?",
     .hex = "50696a616d616cfd206861737461207961f0fd7a20fe6f66f6726520e761627563"
            "616b206"
            "7fc76656e64692e20427567fc6e206861766120e76f6b2067fc7a656c2c206465f"
            "0696c20"
            "6d693f"},
    {.language = "turkish",
     .encoding = "iso-8859-9",
     .text = "Pijamalı hasta yağız şoföre çabucak güvendi. Bugün hava çok "
             "güzel, değil "
             "mi?",
     .hex = "50696a616d616cfd206861737461207961f0fd7a20fe6f66f6726520e761627563"
            "616b206"
            "7fc76656e64692e20427567fc6e206861766120e76f6b2067fc7a656c2c206465f"
            "0696c20"
            "6d693f"},
    {.language = "thai",
     .encoding = "windows-874",
     .text = "สวัสดีครับ วันนี้อากาศดีมาก ไปเดินเล่นกันไหม",
     .hex = "cac7d1cab4d5a4c3d1ba20c7d1b9b9d5e9cdd2a1d2c8b4d5c1d2a120e4bbe0b4d4"
            "b9e0c5e"
            "8b9a1d1b9e4cbc1"},
    {.language = "arabic",
     .encoding = "windows-1256",
     .text = "مرحبا بالعالم، كيف حالك اليوم؟ أتمنى أن تكون بخير.",
     .hex = "e3d1cdc8c720c8c7e1dac7e1e3a120dfeddd20cdc7e1df20c7e1ede6e3bf20c3ca"
            "e3e4ec2"
            "0c3e420cadfe6e420c8ceedd12e"},
    {.language = "arabic",
     .encoding = "iso-8859-6",
     .text = "مرحبا بالعالم، كيف حالك اليوم؟ أتمنى أن تكون بخير.",
     .hex = "e5d1cdc8c720c8c7e4d9c7e4e5ac20e3eae120cdc7e4e320c7e4eae8e5bf20c3ca"
            "e5e6e92"
            "0c3e620cae3e8e620c8ceead12e"},
    {.language = "french",
     .encoding = "windows-1252",
     .text =
         "Où est-il allé hier soir ? Il a mangé des crêpes à Noël, très bien.",
     .hex = "4ff9206573742d696c20616c6ce9206869657220736f6972203f20496c2061206d"
            "616e67e"
            "920646573206372ea70657320e0204e6feb6c2c207472e873206269656e2e"},
    {.language = "german",
     .encoding = "windows-1252",
     .text = "Über die Straße gehen wir zum Fußballspiel, während es draußen "
             "regnet.",
     .hex =
         "dc626572206469652053747261df6520676568656e20776972207a756d204675df626"
         "16c6"
         "c737069656c2c2077e46872656e642065732064726175df656e207265676e65742e"},
    {.language = "spanish",
     .encoding = "windows-1252",
     .text =
         "¿Qué tal estás? Mañana iremos a la montaña, después de la reunión.",
     .hex = "bf5175e92074616c20657374e1733f204d61f1616e61206972656d6f732061206c"
            "61206d6"
            "f6e7461f1612c206465737075e973206465206c61207265756e69f36e2e"},
    {.language = "portuguese",
     .encoding = "windows-1252",
     .text = "A tradução não é uma ação fácil, mas é necessária para você.",
     .hex = "41207472616475e7e36f206ee36f20e920756d612061e7e36f2066e163696c2c20"
            "6d61732"
            "0e9206e6563657373e1726961207061726120766f63ea2e"},
    {.language = "finnish",
     .encoding = "windows-1252",
     .text = "Hyvää huomenta, tänään sataa räntää ja on todella kylmä ulkona.",
     .hex = "487976e4e42068756f6d656e74612c2074e46ee4e46e2073617461612072e46e74"
            "e4e4206"
            "a61206f6e20746f64656c6c61206b796c6de420756c6b6f6e612e"},
}};

bool SameTable(std::string_view first, std::string_view second) {
  const SingleByteEncoding* left = FindSingleByteEncoding(first);
  const SingleByteEncoding* right = FindSingleByteEncoding(second);
  return left != nullptr && right != nullptr &&
         std::ranges::equal(std::span(left->code_points).subspan(32),
                            std::span(right->code_points).subspan(32));
}

std::string Decode(std::string_view name, std::string_view bytes) {
  const SingleByteEncoding* encoding = FindSingleByteEncoding(name);
  EXPECT_NE(encoding, nullptr) << name;
  return encoding == nullptr ? std::string()
                             : DecodeSingleByte(*encoding, bytes);
}

TEST(SingleByteEncodingTest, DecodesRepresentativeBytesOfEachFamily) {
  EXPECT_EQ(Decode("windows-1252", "\x80"), "\xe2\x82\xac");
  EXPECT_EQ(Decode("windows-1252", "\x81"), "\xc2\x81");
  EXPECT_EQ(Decode("iso-8859-1", "\x80\xe9"), "\xc2\x80\xc3\xa9");
  EXPECT_EQ(Decode("iso-8859-15", "\xa4"), "\xe2\x82\xac");
  EXPECT_EQ(Decode("windows-1250", "\xb9"), "\xc4\x85");
  EXPECT_EQ(Decode("iso-8859-2", "\xb1"), "\xc4\x85");
  EXPECT_EQ(Decode("windows-1251", "\xe0"), "\xd0\xb0");
  EXPECT_EQ(Decode("iso-8859-5", "\xd0"), "\xd0\xb0");
  EXPECT_EQ(Decode("iso-8859-7", "\xe1"), "\xce\xb1");
  EXPECT_EQ(Decode("windows-874", "\xa1"), "\xe0\xb8\x81");
  EXPECT_EQ(Decode("iso-8859-3", "\xa5"), "\xef\xbf\xbd");
  EXPECT_EQ(Decode("windows-1253", "\xaa"), "\xef\xbf\xbd");
  EXPECT_EQ(Decode("iso-8859-1", "plain"), "plain");
}

TEST(SingleByteEncodingTest, ResolvesNamesAndAliases) {
  struct Alias {
    std::string_view name;
    std::string_view canonical;
  };
  const std::array<Alias, 14> aliases = {{
      {.name = "Latin1", .canonical = "iso-8859-1"},
      {.name = "latin2", .canonical = "iso-8859-2"},
      {.name = "LATIN5", .canonical = "iso-8859-9"},
      {.name = "latin10", .canonical = "iso-8859-16"},
      {.name = "ISO_8859-2", .canonical = "iso-8859-2"},
      {.name = "iso8859-15", .canonical = "iso-8859-15"},
      {.name = "iso-8859-11", .canonical = "iso-8859-11"},
      {.name = "tis-620", .canonical = "iso-8859-11"},
      {.name = "cp1250", .canonical = "windows-1250"},
      {.name = "CP1252", .canonical = "windows-1252"},
      {.name = "windows1251", .canonical = "windows-1251"},
      {.name = "Windows-1258", .canonical = "windows-1258"},
      {.name = "cp874", .canonical = "windows-874"},
      {.name = "cyrillic", .canonical = "iso-8859-5"},
  }};
  for (const Alias& alias : aliases) {
    SCOPED_TRACE(alias.name);
    const SingleByteEncoding* encoding = FindSingleByteEncoding(alias.name);
    ASSERT_NE(encoding, nullptr);
    EXPECT_EQ(encoding->name, alias.canonical);
  }
  for (const std::string_view unknown :
       {"shift_jis", "gb18030", "iso-8859-12", "windows-1259", "", "utf-8"}) {
    SCOPED_TRACE(unknown);
    EXPECT_EQ(FindSingleByteEncoding(unknown), nullptr);
  }
}

TEST(SingleByteEncodingTest, EveryTableDecodesAllHighBytesToValidText) {
  for (const SingleByteEncoding& encoding : SingleByteEncodings()) {
    SCOPED_TRACE(encoding.name);
    std::string bytes;
    for (int value = 0x80; value <= 0xff; ++value) {
      bytes.push_back(static_cast<char>(value));
    }
    const std::string text = DecodeSingleByte(encoding, bytes);
    EXPECT_GE(text.size(), bytes.size());
    EXPECT_TRUE(IsStrictUtf8(text));
    EXPECT_EQ(FindSingleByteEncoding(encoding.name), &encoding);
  }
}

TEST(SingleByteEncodingTest, DetectsTheEncodingOfRealisticSubtitleText) {
  const SingleByteEncoding* preferred = FindSingleByteEncoding("windows-1252");
  ASSERT_NE(preferred, nullptr);
  for (const Sample& sample : kSamples) {
    SCOPED_TRACE(std::string(sample.language) + " " +
                 std::string(sample.encoding));
    const std::string bytes = FromHex(sample.hex);
    const SingleByteDetection detection =
        DetectSingleByteEncoding(bytes, preferred);
    ASSERT_NE(detection.encoding, nullptr);
    EXPECT_LE(detection.confidence, 0.95);
    EXPECT_EQ(DecodeSingleByte(*detection.encoding, bytes), sample.text);
    const std::string_view siblings = detection.encoding->name;
    EXPECT_TRUE(siblings == sample.encoding ||
                SameTable(siblings, sample.encoding));
  }
}

TEST(SingleByteEncodingTest, SeparatesEncodingsThatDifferInTheirLetters) {
  const SingleByteEncoding* preferred = FindSingleByteEncoding("windows-1252");
  for (const Sample& sample : kSamples) {
    if (sample.language != "polish" && sample.language != "russian" &&
        sample.language != "czech" && sample.language != "french") {
      continue;
    }
    SCOPED_TRACE(std::string(sample.language) + " " +
                 std::string(sample.encoding));
    const SingleByteDetection detection =
        DetectSingleByteEncoding(FromHex(sample.hex), preferred);
    ASSERT_NE(detection.encoding, nullptr);
    EXPECT_EQ(detection.encoding->name, sample.encoding);
  }
}

TEST(SingleByteEncodingTest, TheConfiguredFallbackWinsAnAmbiguousChoice) {
  const std::string bytes = "caf\xe9";
  const SingleByteDetection windows =
      DetectSingleByteEncoding(bytes, FindSingleByteEncoding("windows-1252"));
  ASSERT_NE(windows.encoding, nullptr);
  EXPECT_EQ(windows.encoding->name, "windows-1252");
  const SingleByteDetection latin =
      DetectSingleByteEncoding(bytes, FindSingleByteEncoding("iso-8859-1"));
  ASSERT_NE(latin.encoding, nullptr);
  EXPECT_EQ(latin.encoding->name, "iso-8859-1");
  const SingleByteDetection none = DetectSingleByteEncoding(bytes, nullptr);
  ASSERT_NE(none.encoding, nullptr);
  EXPECT_EQ(none.encoding->name, "windows-1252");
}

TEST(SingleByteEncodingTest, MultibyteDetectionLeavesSingleByteTextAlone) {
  const auto converter = penumbra::CreatePlatformSubtitleCharsetConverter();
  for (const Sample& sample : kSamples) {
    SCOPED_TRACE(std::string(sample.language) + " " +
                 std::string(sample.encoding));
    EXPECT_FALSE(
        DetectMultibyteEncoding(*converter, FromHex(sample.hex), std::nullopt)
            .has_value());
  }
  for (const std::string_view bytes :
       {"It was 30\xb0 outside today.", "\xa9 2024 Studio Archive",
        "Mix 2 \xbd cups of flour", "Price: \xa3 20 or \x80 25",
        "f\xfcr m\xf6glich s\xfc\xdf", "\xc4\xe0 \xed\xe5\xf2"}) {
    SCOPED_TRACE(bytes);
    EXPECT_FALSE(
        DetectMultibyteEncoding(*converter, bytes, std::nullopt).has_value());
  }
}

TEST(SingleByteEncodingTest, IsolatedSymbolsDoNotMoveTextOffTheFallback) {
  const SingleByteEncoding* preferred = FindSingleByteEncoding("windows-1252");
  for (const std::string_view bytes :
       {"It was 30\xb0 outside today.", "\xa9 2024 Studio Archive",
        "Mix 2 \xbd cups of flour", "5 \xd7 3 equals fifteen",
        "Price: \xa3 20 or \x80 25",
        "It is 30\xb0 now, 20\xb0 later and 10\xb0 at night.",
        "\xa9 2024 and \xa9 2025 Studio Archive",
        "5 \xd7 3, 6 \xd7 7, 8 \xd7 9"}) {
    SCOPED_TRACE(bytes);
    const SingleByteDetection detection =
        DetectSingleByteEncoding(bytes, preferred);
    EXPECT_TRUE(detection.encoding == nullptr ||
                detection.encoding->name == "windows-1252");
  }
}

TEST(SingleByteEncodingTest, ReportsNothingForBytesNoEncodingExplains) {
  EXPECT_EQ(DetectSingleByteEncoding("\x80", nullptr).encoding, nullptr);
  EXPECT_EQ(DetectSingleByteEncoding("", nullptr).encoding, nullptr);
  EXPECT_EQ(DetectSingleByteEncoding("ascii only", nullptr).encoding, nullptr);
  const std::string multibyte = "\x82\xa0\x82\xa2\x82\xa4\x82\xa6\x82\xa8";
  EXPECT_EQ(DetectSingleByteEncoding(multibyte, nullptr).encoding, nullptr);
}

}
}
