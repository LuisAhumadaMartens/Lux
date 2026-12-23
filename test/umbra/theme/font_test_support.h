#ifndef UMBRA_THEME_TEST_FONT_TEST_SUPPORT_H_
#define UMBRA_THEME_TEST_FONT_TEST_SUPPORT_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "umbra/theme/font_sfnt.h"

namespace umbra::theme::font_testing {

struct FontSpec {
  size_t glyphs = 2;
  uint16_t embedding = 0;
  bool hinting_tables = false;
  bool glyph_instructions = false;
  bool composite_instructions = false;
};

inline void U16(std::string& out, uint16_t value) {
  out.push_back(static_cast<char>(value >> 8));
  out.push_back(static_cast<char>(value & 0xFF));
}

inline void U32(std::string& out, uint32_t value) {
  U16(out, static_cast<uint16_t>(value >> 16));
  U16(out, static_cast<uint16_t>(value & 0xFFFF));
}

inline void Zeros(std::string& out, size_t count) { out.append(count, '\0'); }

inline std::string HeadTable() {
  std::string out;
  U32(out, 0x00010000);
  U32(out, 0x00010000);
  U32(out, 0);
  U32(out, 0x5F0F3CF5);
  U16(out, 0x000B);
  U16(out, 1000);
  Zeros(out, 16);
  U16(out, 0);
  U16(out, 0);
  U16(out, 500);
  U16(out, 700);
  U16(out, 0);
  U16(out, 8);
  U16(out, 2);
  U16(out, 1);
  U16(out, 0);
  return out;
}

inline std::string HheaTable() {
  std::string out;
  U32(out, 0x00010000);
  U16(out, 800);
  U16(out, static_cast<uint16_t>(-200));
  U16(out, 0);
  U16(out, 600);
  U16(out, 0);
  U16(out, 0);
  U16(out, 500);
  U16(out, 1);
  U16(out, 0);
  U16(out, 0);
  Zeros(out, 8);
  U16(out, 0);
  U16(out, 1);
  return out;
}

inline std::string MaxpTable(size_t glyphs) {
  std::string out;
  U32(out, 0x00010000);
  U16(out, static_cast<uint16_t>(glyphs));
  U16(out, 3);
  U16(out, 1);
  U16(out, 0);
  U16(out, 0);
  U16(out, 2);
  U16(out, 0);
  U16(out, 0);
  U16(out, 0);
  U16(out, 0);
  U16(out, 0);
  U16(out, 0);
  U16(out, 0);
  U16(out, 0);
  return out;
}

inline std::string HmtxTable(size_t glyphs) {
  std::string out;
  U16(out, 600);
  U16(out, 0);
  Zeros(out, 2 * (glyphs - 1));
  return out;
}

inline std::string CmapTable() {
  std::string out;
  U16(out, 0);
  U16(out, 1);
  U16(out, 3);
  U16(out, 1);
  U32(out, 12);
  U16(out, 4);
  U16(out, 32);
  U16(out, 0);
  U16(out, 4);
  U16(out, 4);
  U16(out, 1);
  U16(out, 0);
  U16(out, 0x41);
  U16(out, 0xFFFF);
  U16(out, 0);
  U16(out, 0x41);
  U16(out, 0xFFFF);
  U16(out, static_cast<uint16_t>(1 - 0x41));
  U16(out, 1);
  U16(out, 0);
  U16(out, 0);
  return out;
}

inline std::string Utf16(const std::string& text) {
  std::string out;
  for (const char value : text) {
    U16(out, static_cast<uint16_t>(value));
  }
  return out;
}

inline std::string NameTable() {
  const std::vector<std::pair<uint16_t, std::string>> names = {
      {1, "Test"}, {2, "Regular"}, {4, "Test Regular"}, {6, "Test-Regular"}};
  std::string strings;
  std::string records;
  for (const auto& [id, text] : names) {
    const std::string encoded = Utf16(text);
    U16(records, 3);
    U16(records, 1);
    U16(records, 0x409);
    U16(records, id);
    U16(records, static_cast<uint16_t>(encoded.size()));
    U16(records, static_cast<uint16_t>(strings.size()));
    strings += encoded;
  }
  std::string out;
  U16(out, 0);
  U16(out, static_cast<uint16_t>(names.size()));
  U16(out, static_cast<uint16_t>(6 + records.size()));
  return out + records + strings;
}

inline std::string Os2Table(uint16_t embedding) {
  std::string out;
  U16(out, 3);
  U16(out, 600);
  U16(out, 400);
  U16(out, 5);
  U16(out, embedding);
  U16(out, 650);
  U16(out, 600);
  U16(out, 0);
  U16(out, 140);
  U16(out, 650);
  U16(out, 600);
  U16(out, 0);
  U16(out, 480);
  U16(out, 50);
  U16(out, 100);
  U16(out, 0);
  Zeros(out, 10);
  U32(out, 1);
  U32(out, 0);
  U32(out, 0);
  U32(out, 0);
  out += "TEST";
  U16(out, 0x40);
  U16(out, 0x41);
  U16(out, 0x41);
  U16(out, 800);
  U16(out, static_cast<uint16_t>(-200));
  U16(out, 0);
  U16(out, 800);
  U16(out, 200);
  U32(out, 1);
  U32(out, 0);
  U16(out, 500);
  U16(out, 700);
  U16(out, 0);
  U16(out, 0x20);
  U16(out, 1);
  return out;
}

inline std::string PostTable() {
  std::string out;
  U32(out, 0x00030000);
  U32(out, 0);
  U16(out, static_cast<uint16_t>(-100));
  U16(out, 50);
  U32(out, 0);
  Zeros(out, 16);
  return out;
}

inline std::string Triangle(size_t instructions) {
  std::string out;
  U16(out, 1);
  U16(out, 0);
  U16(out, 0);
  U16(out, 500);
  U16(out, 700);
  U16(out, 2);
  U16(out, static_cast<uint16_t>(instructions));
  out.append(instructions, '\x01');
  out.append(3, '\x01');
  U16(out, 0);
  U16(out, 500);
  U16(out, static_cast<uint16_t>(-250));
  U16(out, 0);
  U16(out, 0);
  U16(out, 700);
  while (out.size() % 4 != 0) {
    out.push_back('\0');
  }
  return out;
}

inline std::string Composite(bool instructions) {
  std::string out;
  U16(out, static_cast<uint16_t>(-1));
  U16(out, 0);
  U16(out, 0);
  U16(out, 500);
  U16(out, 700);
  U16(out, instructions ? 0x0103 : 0x0003);
  U16(out, 1);
  U16(out, 10);
  U16(out, 20);
  if (instructions) {
    U16(out, 2);
    U16(out, 0x0101);
  }
  while (out.size() % 4 != 0) {
    out.push_back('\0');
  }
  return out;
}

inline std::string TrueTypeFont(const FontSpec& spec) {
  std::string glyf;
  std::string loca;
  U32(loca, 0);
  U32(loca, 0);
  glyf += Triangle(spec.glyph_instructions ? 4 : 0);
  U32(loca, static_cast<uint32_t>(glyf.size()));
  size_t index = 2;
  if (spec.composite_instructions) {
    glyf += Composite(true);
    U32(loca, static_cast<uint32_t>(glyf.size()));
    ++index;
  }
  for (; index < spec.glyphs; ++index) {
    U32(loca, static_cast<uint32_t>(glyf.size()));
  }
  std::vector<std::pair<std::string, std::string>> tables = {
      {"OS/2", Os2Table(spec.embedding)},
      {"cmap", CmapTable()},
      {"glyf", glyf},
      {"head", HeadTable()},
      {"hhea", HheaTable()},
      {"hmtx", HmtxTable(spec.glyphs)},
      {"loca", loca},
      {"maxp", MaxpTable(spec.glyphs)},
      {"name", NameTable()},
      {"post", PostTable()}};
  if (spec.hinting_tables) {
    tables.emplace_back("fpgm", std::string("\xB0\x00", 2));
    tables.emplace_back("prep", std::string("\xB0\x00", 2));
    tables.emplace_back("cvt ", std::string("\x00\x10", 2));
  }
  return BuildSfnt(0x00010000, tables);
}

}

#endif
