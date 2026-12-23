#ifndef LUX_THEME_TOOL_TEST_SUBSET_FONT_SUPPORT_H_
#define LUX_THEME_TOOL_TEST_SUBSET_FONT_SUPPORT_H_

#include <hb-ot.h>
#include <hb.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font_test_support.h"
#include "umbra/theme/font_sfnt.h"

namespace lux::subset_testing {

namespace fonts = umbra::theme::font_testing;

inline constexpr uint16_t kGlyphA = 1;
inline constexpr uint16_t kGlyphB = 2;
inline constexpr uint16_t kGlyphEAcute = 3;
inline constexpr uint16_t kGlyphCyrillic = 4;
inline constexpr uint16_t kGlyphCjk = 5;
inline constexpr uint16_t kGlyphATabular = 6;
inline constexpr uint16_t kGlyphBSmallCap = 7;
inline constexpr size_t kGlyphCount = 8;

struct SubsetFontSpec {
  std::string copyright = "Copyright 2026 Example";
  std::string family = "Example Sans";
  size_t padding_glyphs = 0;
  size_t padding_points = 0;
};

inline std::string RandomPolygon(size_t points, uint32_t& seed) {
  std::string out;
  fonts::U16(out, 1);
  fonts::U16(out, 0);
  fonts::U16(out, 0);
  fonts::U16(out, 0x7FFF);
  fonts::U16(out, 0x7FFF);
  fonts::U16(out, static_cast<uint16_t>(points - 1));
  fonts::U16(out, 0);
  out.append(points, '\x01');
  for (size_t index = 0; index < 2 * points; ++index) {
    seed = (seed * 1664525U) + 1013904223U;
    fonts::U16(out, static_cast<uint16_t>(seed >> 16));
  }
  while (out.size() % 4 != 0) {
    out.push_back('\0');
  }
  return out;
}

inline constexpr uint16_t kPaddingFirstCodepoint = 0x1000;

inline std::string CmapTable(const SubsetFontSpec& spec) {
  std::vector<std::pair<uint16_t, uint16_t>> mapping = {{0x41, kGlyphA},
                                                        {0x42, kGlyphB},
                                                        {0xE9, kGlyphEAcute},
                                                        {0x416, kGlyphCyrillic},
                                                        {0x4E2D, kGlyphCjk}};
  for (size_t index = 0; index < spec.padding_glyphs; ++index) {
    mapping.emplace_back(static_cast<uint16_t>(kPaddingFirstCodepoint + index),
                         static_cast<uint16_t>(kGlyphCount + index));
  }
  std::ranges::sort(mapping);
  const auto segments = static_cast<uint16_t>(mapping.size() + 1);
  std::string ends;
  std::string starts;
  std::string deltas;
  std::string offsets;
  for (const auto& [code, glyph] : mapping) {
    fonts::U16(ends, code);
    fonts::U16(starts, code);
    fonts::U16(deltas, static_cast<uint16_t>(glyph - code));
    fonts::U16(offsets, 0);
  }
  fonts::U16(ends, 0xFFFF);
  fonts::U16(starts, 0xFFFF);
  fonts::U16(deltas, 1);
  fonts::U16(offsets, 0);
  std::string subtable;
  fonts::U16(subtable, 4);
  fonts::U16(subtable, static_cast<uint16_t>(16 + (8 * segments)));
  fonts::U16(subtable, 0);
  fonts::U16(subtable, static_cast<uint16_t>(segments * 2));
  uint16_t selector = 0;
  while ((1U << (selector + 1)) <= segments) {
    ++selector;
  }
  const auto search_range = static_cast<uint16_t>(2U << selector);
  fonts::U16(subtable, search_range);
  fonts::U16(subtable, selector);
  fonts::U16(subtable, static_cast<uint16_t>((segments * 2) - search_range));
  subtable += ends;
  fonts::U16(subtable, 0);
  subtable += starts + deltas + offsets;
  std::string out;
  fonts::U16(out, 0);
  fonts::U16(out, 1);
  fonts::U16(out, 3);
  fonts::U16(out, 1);
  fonts::U32(out, 12);
  return out + subtable;
}

inline std::string SingleSubstitution(uint16_t from, uint16_t to) {
  std::string substitution;
  fonts::U16(substitution, 2);
  fonts::U16(substitution, 8);
  fonts::U16(substitution, 1);
  fonts::U16(substitution, to);
  fonts::U16(substitution, 1);
  fonts::U16(substitution, 1);
  fonts::U16(substitution, from);
  std::string lookup;
  fonts::U16(lookup, 1);
  fonts::U16(lookup, 0);
  fonts::U16(lookup, 1);
  fonts::U16(lookup, 8);
  return lookup + substitution;
}

inline std::string FeatureTable(uint16_t lookup) {
  std::string out;
  fonts::U16(out, 0);
  fonts::U16(out, 1);
  fonts::U16(out, lookup);
  return out;
}

inline std::string GsubTable() {
  const std::string tnum_lookup = SingleSubstitution(kGlyphA, kGlyphATabular);
  const std::string smcp_lookup = SingleSubstitution(kGlyphB, kGlyphBSmallCap);
  std::string lookups;
  fonts::U16(lookups, 2);
  fonts::U16(lookups, 6);
  fonts::U16(lookups, static_cast<uint16_t>(6 + tnum_lookup.size()));
  lookups += tnum_lookup + smcp_lookup;
  std::string features;
  fonts::U16(features, 2);
  features += "smcp";
  fonts::U16(features, 14);
  features += "tnum";
  fonts::U16(features, 20);
  features += FeatureTable(1) + FeatureTable(0);
  std::string language;
  fonts::U16(language, 0);
  fonts::U16(language, 0xFFFF);
  fonts::U16(language, 2);
  fonts::U16(language, 0);
  fonts::U16(language, 1);
  std::string script;
  fonts::U16(script, 4);
  fonts::U16(script, 0);
  script += language;
  std::string scripts;
  fonts::U16(scripts, 1);
  scripts += "DFLT";
  fonts::U16(scripts, 8);
  scripts += script;
  std::string out;
  fonts::U32(out, 0x00010000);
  fonts::U16(out, 10);
  fonts::U16(out, static_cast<uint16_t>(10 + scripts.size()));
  fonts::U16(out, static_cast<uint16_t>(10 + scripts.size() + features.size()));
  return out + scripts + features + lookups;
}

inline std::string NameTable(const SubsetFontSpec& spec) {
  const std::vector<std::pair<uint16_t, std::string>> names = {
      {0, spec.copyright},
      {1, spec.family},
      {2, "Regular"},
      {4, spec.family + " Regular"},
      {6, "Example-Regular"}};
  std::string strings;
  std::string records;
  for (const auto& [id, text] : names) {
    const std::string encoded = fonts::Utf16(text);
    fonts::U16(records, 3);
    fonts::U16(records, 1);
    fonts::U16(records, 0x409);
    fonts::U16(records, id);
    fonts::U16(records, static_cast<uint16_t>(encoded.size()));
    fonts::U16(records, static_cast<uint16_t>(strings.size()));
    strings += encoded;
  }
  std::string out;
  fonts::U16(out, 0);
  fonts::U16(out, static_cast<uint16_t>(names.size()));
  fonts::U16(out, static_cast<uint16_t>(6 + records.size()));
  return out + records + strings;
}

inline std::string SubsetFont(const SubsetFontSpec& spec) {
  const size_t glyphs = kGlyphCount + spec.padding_glyphs;
  std::string glyf;
  std::string loca;
  fonts::U32(loca, 0);
  fonts::U32(loca, 0);
  uint32_t seed = 1;
  for (size_t index = 1; index < glyphs; ++index) {
    glyf += index < kGlyphCount || spec.padding_points == 0
                ? fonts::Triangle(0)
                : RandomPolygon(spec.padding_points, seed);
    fonts::U32(loca, static_cast<uint32_t>(glyf.size()));
  }
  return umbra::theme::BuildSfnt(0x00010000,
                                 {{"GSUB", GsubTable()},
                                  {"OS/2", fonts::Os2Table(0)},
                                  {"cmap", CmapTable(spec)},
                                  {"glyf", glyf},
                                  {"head", fonts::HeadTable()},
                                  {"hhea", fonts::HheaTable()},
                                  {"hmtx", fonts::HmtxTable(glyphs)},
                                  {"loca", loca},
                                  {"maxp", fonts::MaxpTable(glyphs)},
                                  {"name", NameTable(spec)},
                                  {"post", fonts::PostTable()}});
}

struct OpenFont {
  explicit OpenFont(std::string_view bytes)
      : blob(hb_blob_create(bytes.data(),
                            static_cast<unsigned int>(bytes.size()),
                            HB_MEMORY_MODE_DUPLICATE, nullptr, nullptr)),
        face(hb_face_create(blob, 0)) {}
  ~OpenFont() {
    hb_face_destroy(face);
    hb_blob_destroy(blob);
  }
  OpenFont(const OpenFont&) = delete;
  OpenFont& operator=(const OpenFont&) = delete;

  [[nodiscard]] std::set<uint32_t> Unicodes() const {
    hb_set_t* set = hb_set_create();
    hb_face_collect_unicodes(face, set);
    std::set<uint32_t> out;
    for (hb_codepoint_t code = HB_SET_VALUE_INVALID;
         hb_set_next(set, &code) != 0;) {
      out.insert(code);
    }
    hb_set_destroy(set);
    return out;
  }

  [[nodiscard]] std::set<std::string> Features() const {
    unsigned int count = 16;
    std::array<hb_tag_t, 16> tags = {};
    hb_ot_layout_table_get_feature_tags(face, HB_OT_TAG_GSUB, 0, &count,
                                        tags.data());
    std::set<std::string> out;
    for (unsigned int index = 0; index < count; ++index) {
      std::array<char, 5> text = {};
      hb_tag_to_string(tags.at(index), text.data());
      out.insert(text.data());
    }
    return out;
  }

  hb_blob_t* blob;
  hb_face_t* face;
};

}

#endif
