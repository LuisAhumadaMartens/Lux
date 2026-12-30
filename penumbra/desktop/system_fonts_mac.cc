#include <CoreFoundation/CFArray.h>
#include <CoreFoundation/CFBase.h>
#include <CoreFoundation/CFString.h>
#include <CoreFoundation/CFURL.h>
#include <CoreGraphics/CGFont.h>
#include <CoreText/CTFont.h>
#include <CoreText/CTFontDescriptor.h>
#include <MacTypes.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "penumbra/desktop/system_fonts.h"
#include "penumbra/interface/system_fonts.h"

namespace penumbra::desktop {
namespace {

constexpr std::size_t kMaxCandidates = 4;
constexpr double kProbeSize = 16;
constexpr std::size_t kMaxNameBytes = 1024;
constexpr std::size_t kMaxPathBytes = 4096;

struct Release {
  void operator()(CFTypeRef object) const { CFRelease(object); }
};

template <typename T>
using Ref = std::unique_ptr<std::remove_pointer_t<T>, Release>;

Ref<CFStringRef> MakeString(std::string_view text) {
  return Ref<CFStringRef>(CFStringCreateWithBytes(
      kCFAllocatorDefault, reinterpret_cast<const UInt8*>(text.data()),
      static_cast<CFIndex>(text.size()), kCFStringEncodingUTF8,
      static_cast<Boolean>(false)));
}

std::string ToString(CFStringRef text) {
  std::array<char, kMaxNameBytes> buffer{};
  if (text == nullptr || CFStringGetCString(text, buffer.data(), buffer.size(),
                                            kCFStringEncodingUTF8) == 0) {
    return {};
  }
  return buffer.data();
}

struct CodePoint {
  std::array<UniChar, 2> units{};
  CFIndex length = 0;
};

CodePoint Encode(char32_t code_point) {
  CodePoint encoded;
  encoded.length =
      CFStringGetSurrogatePairForLongCharacter(
          static_cast<UTF32Char>(code_point), encoded.units.data()) != 0
          ? 2
          : 1;
  if (encoded.length == 1) {
    encoded.units[0] = static_cast<UniChar>(code_point);
  }
  return encoded;
}

bool Covers(CTFontRef font, const CodePoint& code_point) {
  std::array<CGGlyph, 2> glyphs{};
  return CTFontGetGlyphsForCharacters(font, code_point.units.data(),
                                      glyphs.data(), code_point.length);
}

bool HasDrawableOutlines(CTFontRef font) {
  const Ref<CFArrayRef> tables(
      CTFontCopyAvailableTables(font, kCTFontTableOptionNoOptions));
  if (!tables) {
    return false;
  }
  bool outlines = false;
  for (CFIndex index = 0; index < CFArrayGetCount(tables.get()); ++index) {
    const auto tag =
        static_cast<CTFontTableTag>(reinterpret_cast<std::uintptr_t>(
            CFArrayGetValueAtIndex(tables.get(), index)));
    if (tag == kCTFontTableSbix || tag == kCTFontTableCBDT) {
      return false;
    }
    outlines = outlines || tag == kCTFontTableGlyf || tag == kCTFontTableCFF ||
               tag == kCTFontTableCFF2;
  }
  return outlines;
}

std::filesystem::path PathOf(CTFontRef font) {
  const Ref<CFURLRef> url(
      static_cast<CFURLRef>(CTFontCopyAttribute(font, kCTFontURLAttribute)));
  std::array<UInt8, kMaxPathBytes> buffer{};
  if (!url ||
      CFURLGetFileSystemRepresentation(url.get(), static_cast<Boolean>(true),
                                       buffer.data(), buffer.size()) == 0) {
    return {};
  }
  return {reinterpret_cast<const char*>(buffer.data())};
}

std::span<const std::string_view> PreferredNames(FontLanguage language) {
  static constexpr std::array<std::string_view, 1> kJapanese{"HiraginoSans-W3"};
  static constexpr std::array<std::string_view, 1> kKorean{
      "AppleSDGothicNeo-Regular"};
  static constexpr std::array<std::string_view, 2> kSimplified{
      "HiraginoSansGB-W3", "STHeitiSC-Light"};
  static constexpr std::array<std::string_view, 2> kTraditional{
      "STHeitiTC-Light", "HiraginoSansGB-W3"};
  switch (language) {
    case FontLanguage::kJapanese:
      return kJapanese;
    case FontLanguage::kKorean:
      return kKorean;
    case FontLanguage::kSimplifiedChinese:
      return kSimplified;
    case FontLanguage::kTraditionalChinese:
      return kTraditional;
    case FontLanguage::kOther:
      break;
  }
  return {};
}

std::span<const std::string_view> GenericNames(GenericFontFamily family) {
  static constexpr std::array<std::string_view, 3> kMonospace{
      "CourierNewPSMT", "Courier", "Menlo-Regular"};
  static constexpr std::array<std::string_view, 2> kSerif{"TimesNewRomanPSMT",
                                                          "Times-Roman"};
  static constexpr std::array<std::string_view, 2> kSansSerif{"Helvetica",
                                                              "ArialMT"};
  switch (family) {
    case GenericFontFamily::kMonospace:
      return kMonospace;
    case GenericFontFamily::kSerif:
      return kSerif;
    case GenericFontFamily::kSansSerif:
      return kSansSerif;
  }
  return {};
}

class CoreTextFontProvider final : public SystemFontProvider {
 public:
  [[nodiscard]] std::vector<SystemFont> FindFallbackFonts(
      char32_t code_point, std::string_view language) const override {
    constexpr char32_t kLastCodePoint = 0x10FFFF;
    constexpr char32_t kFirstSurrogate = 0xD800;
    constexpr char32_t kLastSurrogate = 0xDFFF;
    std::vector<SystemFont> fonts;
    if (code_point > kLastCodePoint ||
        (code_point >= kFirstSurrogate && code_point <= kLastSurrogate)) {
      return fonts;
    }
    const CodePoint encoded = Encode(code_point);
    const Ref<CFStringRef> text(CFStringCreateWithCharacters(
        kCFAllocatorDefault, encoded.units.data(), encoded.length));
    const Ref<CTFontRef> base(
        CTFontCreateWithName(CFSTR("Helvetica"), kProbeSize, nullptr));
    const Ref<CFStringRef> tag =
        language.empty() ? nullptr : MakeString(language);
    if (!text || !base) {
      return fonts;
    }
    const Ref<CTFontRef> chosen(CTFontCreateForStringWithLanguage(
        base.get(), text.get(), CFRangeMake(0, encoded.length), tag.get()));
    Consider(chosen.get(), encoded, fonts);
    for (const std::string_view name :
         PreferredNames(ClassifyFontLanguage(language))) {
      if (const Ref<CTFontRef> font = Named(name)) {
        Consider(font.get(), encoded, fonts);
      }
    }
    ConsiderCascade(base.get(), tag.get(), encoded, fonts);
    return fonts;
  }

  [[nodiscard]] std::vector<SystemFont> FindGenericFonts(
      GenericFontFamily family) const override {
    const CodePoint probe = Encode(U'a');
    std::vector<SystemFont> fonts;
    for (const std::string_view name : GenericNames(family)) {
      if (const Ref<CTFontRef> font = Named(name)) {
        Consider(font.get(), probe, fonts);
      }
    }
    return fonts;
  }

 private:
  [[nodiscard]] static Ref<CTFontRef> Named(std::string_view name) {
    const Ref<CFStringRef> wanted = MakeString(name);
    Ref<CTFontRef> font(
        CTFontCreateWithName(wanted.get(), kProbeSize, nullptr));
    if (font) {
      const Ref<CFStringRef> actual(CTFontCopyPostScriptName(font.get()));
      if (ToString(actual.get()) != name) {
        font.reset();
      }
    }
    return font;
  }

  void Consider(CTFontRef font, const CodePoint& code_point,
                std::vector<SystemFont>& fonts) const {
    if (font == nullptr || fonts.size() >= kMaxCandidates ||
        !Covers(font, code_point)) {
      return;
    }
    const Ref<CFStringRef> name_ref(CTFontCopyPostScriptName(font));
    std::string name = ToString(name_ref.get());
    if (name.empty() || name == "LastResort" || !HasDrawableOutlines(font)) {
      return;
    }
    if (std::ranges::find(fonts, name, &SystemFont::postscript_name) !=
        fonts.end()) {
      return;
    }
    auto data = files_.Open(PathOf(font));
    if (data.has_value()) {
      fonts.push_back({.data = *std::move(data),
                       .face_index = 0,
                       .postscript_name = std::move(name)});
    }
  }

  void ConsiderCascade(CTFontRef base, CFStringRef language,
                       const CodePoint& code_point,
                       std::vector<SystemFont>& fonts) const {
    if (fonts.size() >= kMaxCandidates) {
      return;
    }
    const void* value = language;
    const Ref<CFArrayRef> languages(CFArrayCreate(kCFAllocatorDefault, &value,
                                                  language == nullptr ? 0 : 1,
                                                  &kCFTypeArrayCallBacks));
    const Ref<CFArrayRef> cascade(
        CTFontCopyDefaultCascadeListForLanguages(base, languages.get()));
    if (!cascade) {
      return;
    }
    for (CFIndex index = 0; index < CFArrayGetCount(cascade.get()) &&
                            fonts.size() < kMaxCandidates;
         ++index) {
      const auto* descriptor = static_cast<CTFontDescriptorRef>(
          CFArrayGetValueAtIndex(cascade.get(), index));
      const Ref<CTFontRef> font(
          CTFontCreateWithFontDescriptor(descriptor, kProbeSize, nullptr));
      Consider(font.get(), code_point, fonts);
    }
  }

  mutable FontFileCache files_;
};

}

std::shared_ptr<const SystemFontProvider> CreateSystemFontProvider() {
  return std::make_shared<const CoreTextFontProvider>();
}

}
