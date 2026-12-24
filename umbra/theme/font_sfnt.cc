#include "umbra/theme/font_sfnt.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace umbra::theme {
namespace {

constexpr size_t kSfntHeaderBytes = 12;
constexpr size_t kSfntRecordBytes = 16;
constexpr size_t kMaxTables = 64;
constexpr size_t kWoff2HeaderBytes = 48;
constexpr uint32_t kWoff2Signature = 0x774F4632;
constexpr uint32_t kTrueTypeVersion = 0x00010000;
constexpr uint32_t kOpenTypeVersion = 0x4F54544F;
constexpr uint32_t kTrueVersion = 0x74727565;
constexpr uint16_t kWeHaveInstructions = 0x0100;
constexpr uint16_t kMoreComponents = 0x0020;
constexpr uint16_t kArgumentsAreWords = 0x0001;
constexpr uint16_t kHaveScale = 0x0008;
constexpr uint16_t kHaveXYScale = 0x0040;
constexpr uint16_t kHaveTwoByTwo = 0x0080;

constexpr std::array<std::string_view, 63> kWoff2KnownTags = {
    "cmap", "head", "hhea", "hmtx", "maxp", "name", "OS/2", "post", "cvt ",
    "fpgm", "glyf", "loca", "prep", "CFF ", "VORG", "EBDT", "EBLC", "gasp",
    "hdmx", "kern", "LTSH", "PCLT", "VDMX", "vhea", "vmtx", "BASE", "GDEF",
    "GPOS", "GSUB", "EBSC", "JSTF", "MATH", "CBDT", "CBLC", "COLR", "CPAL",
    "SVG ", "sbix", "acnt", "avar", "bdat", "bloc", "bsln", "cvar", "fdsc",
    "feat", "fmtx", "fvar", "gvar", "hsty", "just", "lcar", "mort", "morx",
    "opbd", "prop", "trak", "Zapf", "Silf", "Glat", "Gloc", "Feat", "Sill"};

std::optional<uint32_t> ReadU32(std::string_view bytes, size_t offset) {
  if (offset > bytes.size() || bytes.size() - offset < 4) {
    return std::nullopt;
  }
  const std::string_view data = bytes.substr(offset, 4);
  return (uint32_t{static_cast<uint8_t>(data[0])} << 24) |
         (uint32_t{static_cast<uint8_t>(data[1])} << 16) |
         (uint32_t{static_cast<uint8_t>(data[2])} << 8) |
         uint32_t{static_cast<uint8_t>(data[3])};
}

std::optional<uint16_t> ReadU16(std::string_view bytes, size_t offset) {
  if (offset > bytes.size() || bytes.size() - offset < 2) {
    return std::nullopt;
  }
  const std::string_view data = bytes.substr(offset, 2);
  return static_cast<uint16_t>((static_cast<uint8_t>(data[0]) << 8) |
                               static_cast<uint8_t>(data[1]));
}

void AppendU16(std::string& out, uint16_t value) {
  out.push_back(static_cast<char>(value >> 8));
  out.push_back(static_cast<char>(value & 0xFF));
}

void AppendU32(std::string& out, uint32_t value) {
  AppendU16(out, static_cast<uint16_t>(value >> 16));
  AppendU16(out, static_cast<uint16_t>(value & 0xFFFF));
}

uint32_t Checksum(std::string_view data) {
  uint32_t sum = 0;
  for (size_t offset = 0; offset < data.size(); offset += 4) {
    uint32_t word = 0;
    for (size_t index = 0; index < 4; ++index) {
      word <<= 8;
      if (offset + index < data.size()) {
        word |= static_cast<uint8_t>(data[offset + index]);
      }
    }
    sum += word;
  }
  return sum;
}

bool IsSfntVersion(uint32_t version) {
  return version == kTrueTypeVersion || version == kOpenTypeVersion ||
         version == kTrueVersion;
}

struct TableRecord {
  std::string tag;
  size_t offset = 0;
  size_t length = 0;
};

std::optional<std::vector<TableRecord>> ReadSfntRecords(std::string_view sfnt) {
  const std::optional<uint32_t> version = ReadU32(sfnt, 0);
  const std::optional<uint16_t> count = ReadU16(sfnt, 4);
  if (!version.has_value() || !IsSfntVersion(*version) || !count.has_value() ||
      *count == 0 || *count > kMaxTables ||
      sfnt.size() < kSfntHeaderBytes + (size_t{*count} * kSfntRecordBytes)) {
    return std::nullopt;
  }
  std::vector<TableRecord> records;
  for (size_t index = 0; index < *count; ++index) {
    const size_t at = kSfntHeaderBytes + (index * kSfntRecordBytes);
    const std::optional<uint32_t> offset = ReadU32(sfnt, at + 8);
    const std::optional<uint32_t> length = ReadU32(sfnt, at + 12);
    if (!offset.has_value() || !length.has_value() || *offset > sfnt.size() ||
        *length > sfnt.size() - *offset) {
      return std::nullopt;
    }
    records.push_back(TableRecord{.tag = std::string(sfnt.substr(at, 4)),
                                  .offset = *offset,
                                  .length = *length});
  }
  return records;
}

std::optional<uint32_t> ReadBase128(std::string_view bytes, size_t& offset) {
  uint32_t value = 0;
  for (size_t index = 0; index < 5; ++index) {
    if (offset >= bytes.size()) {
      return std::nullopt;
    }
    const auto byte = static_cast<uint8_t>(bytes[offset++]);
    if (index == 0 && byte == 0x80) {
      return std::nullopt;
    }
    if ((value & 0xFE000000) != 0) {
      return std::nullopt;
    }
    value = (value << 7) | (byte & 0x7F);
    if ((byte & 0x80) == 0) {
      return value;
    }
  }
  return std::nullopt;
}

std::optional<FontDirectory> ReadWoff2Directory(std::string_view bytes) {
  const std::optional<uint32_t> declared = ReadU32(bytes, 8);
  const std::optional<uint16_t> count = ReadU16(bytes, 12);
  const std::optional<uint32_t> unpacked = ReadU32(bytes, 16);
  if (bytes.size() < kWoff2HeaderBytes || !declared.has_value() ||
      *declared != bytes.size() || !count.has_value() || *count == 0 ||
      *count > kMaxTables || !unpacked.has_value()) {
    return std::nullopt;
  }
  FontDirectory directory;
  directory.format = FontFormat::kWoff2;
  size_t offset = kWoff2HeaderBytes;
  uint64_t stream_bytes = 0;
  for (size_t index = 0; index < *count; ++index) {
    if (offset >= bytes.size()) {
      return std::nullopt;
    }
    const auto flags = static_cast<uint8_t>(bytes[offset++]);
    const size_t tag_index = flags & 0x3F;
    const size_t version = flags >> 6;
    if (tag_index == 63) {
      if (offset + 4 > bytes.size()) {
        return std::nullopt;
      }
      directory.tags.emplace_back(bytes.substr(offset, 4));
      offset += 4;
    } else {
      directory.tags.emplace_back(kWoff2KnownTags.at(tag_index));
    }
    std::optional<uint32_t> length = ReadBase128(bytes, offset);
    if (!length.has_value()) {
      return std::nullopt;
    }
    const std::string& tag = directory.tags.back();
    const bool transformed =
        (tag == "glyf" || tag == "loca") ? version == 0 : version != 0;
    if (transformed) {
      length = ReadBase128(bytes, offset);
      if (!length.has_value()) {
        return std::nullopt;
      }
    }
    stream_bytes += *length;
  }
  directory.unpacked_bytes = static_cast<size_t>(
      std::min<uint64_t>(std::max<uint64_t>(*unpacked, stream_bytes),
                         std::numeric_limits<size_t>::max()));
  return directory;
}

struct GlyphLayout {
  std::vector<size_t> offsets;
  std::string_view glyf;
};

std::optional<GlyphLayout> ReadGlyphLayout(std::string_view sfnt) {
  const std::optional<std::string_view> head = FindSfntTable(sfnt, "head");
  const std::optional<std::string_view> loca = FindSfntTable(sfnt, "loca");
  const std::optional<std::string_view> glyf = FindSfntTable(sfnt, "glyf");
  const std::optional<uint16_t> glyphs = SfntGlyphCount(sfnt);
  if (!head.has_value() || !loca.has_value() || !glyf.has_value() ||
      !glyphs.has_value()) {
    return std::nullopt;
  }
  const std::optional<uint16_t> format = ReadU16(*head, 50);
  if (!format.has_value() || *format > 1) {
    return std::nullopt;
  }
  GlyphLayout layout;
  layout.glyf = *glyf;
  const size_t entry_bytes = *format == 0 ? 2 : 4;
  if (loca->size() < ((size_t{*glyphs} + 1) * entry_bytes)) {
    return std::nullopt;
  }
  for (size_t index = 0; index <= *glyphs; ++index) {
    size_t value = 0;
    if (*format == 0) {
      value = size_t{ReadU16(*loca, index * 2).value_or(0)} * 2;
    } else {
      value = ReadU32(*loca, index * 4).value_or(0);
    }
    if (value > glyf->size() ||
        (!layout.offsets.empty() && value < layout.offsets.back())) {
      return std::nullopt;
    }
    layout.offsets.push_back(value);
  }
  return layout;
}

struct GlyphParts {
  size_t instruction_offset = 0;
  size_t instruction_length = 0;
  size_t components_end = 0;
  bool composite = false;
  std::vector<size_t> component_flag_offsets;
};

std::optional<GlyphParts> ParseGlyph(std::string_view glyph) {
  GlyphParts parts;
  const std::optional<uint16_t> contours = ReadU16(glyph, 0);
  if (!contours.has_value() || glyph.size() < 10) {
    return std::nullopt;
  }
  if (static_cast<int16_t>(*contours) >= 0) {
    const size_t at = 10 + (size_t{*contours} * 2);
    const std::optional<uint16_t> length = ReadU16(glyph, at);
    if (!length.has_value() || at + 2 + *length > glyph.size()) {
      return std::nullopt;
    }
    parts.instruction_offset = at;
    parts.instruction_length = *length;
    return parts;
  }
  parts.composite = true;
  size_t at = 10;
  bool instructions = false;
  while (true) {
    const std::optional<uint16_t> flags = ReadU16(glyph, at);
    if (!flags.has_value()) {
      return std::nullopt;
    }
    parts.component_flag_offsets.push_back(at);
    instructions = instructions || (*flags & kWeHaveInstructions) != 0;
    at += 4 + ((*flags & kArgumentsAreWords) != 0 ? 4 : 2);
    if ((*flags & kHaveScale) != 0) {
      at += 2;
    } else if ((*flags & kHaveXYScale) != 0) {
      at += 4;
    } else if ((*flags & kHaveTwoByTwo) != 0) {
      at += 8;
    }
    if (at > glyph.size()) {
      return std::nullopt;
    }
    if ((*flags & kMoreComponents) == 0) {
      break;
    }
  }
  parts.components_end = at;
  if (instructions) {
    const std::optional<uint16_t> length = ReadU16(glyph, at);
    if (!length.has_value() || at + 2 + *length > glyph.size()) {
      return std::nullopt;
    }
    parts.instruction_offset = at;
    parts.instruction_length = *length;
  } else {
    parts.instruction_offset = glyph.size();
  }
  return parts;
}

std::string StripGlyph(std::string_view glyph, const GlyphParts& parts) {
  std::string out;
  if (!parts.composite) {
    out.append(glyph.substr(0, parts.instruction_offset));
    AppendU16(out, 0);
    out.append(
        glyph.substr(parts.instruction_offset + 2 + parts.instruction_length));
    return out;
  }
  out.append(glyph.substr(0, parts.components_end));
  for (const size_t offset : parts.component_flag_offsets) {
    const uint16_t flags = ReadU16(glyph, offset).value_or(0);
    const uint16_t cleared =
        flags & static_cast<uint16_t>(~kWeHaveInstructions);
    out[offset] = static_cast<char>(cleared >> 8);
    out[offset + 1] = static_cast<char>(cleared & 0xFF);
  }
  return out;
}

}

std::optional<FontDirectory> ReadFontDirectory(std::string_view bytes) {
  const std::optional<uint32_t> signature = ReadU32(bytes, 0);
  if (!signature.has_value()) {
    return std::nullopt;
  }
  if (*signature == kWoff2Signature) {
    return ReadWoff2Directory(bytes);
  }
  const std::optional<std::vector<TableRecord>> records =
      ReadSfntRecords(bytes);
  if (!records.has_value()) {
    return std::nullopt;
  }
  FontDirectory directory;
  directory.format = FontFormat::kSfnt;
  directory.unpacked_bytes = bytes.size();
  for (const TableRecord& record : *records) {
    directory.tags.push_back(record.tag);
  }
  return directory;
}

std::optional<std::string_view> FindSfntTable(std::string_view sfnt,
                                              std::string_view tag) {
  const std::optional<std::vector<TableRecord>> records = ReadSfntRecords(sfnt);
  if (!records.has_value()) {
    return std::nullopt;
  }
  for (const TableRecord& record : *records) {
    if (record.tag == tag) {
      return sfnt.substr(record.offset, record.length);
    }
  }
  return std::nullopt;
}

std::optional<uint16_t> SfntGlyphCount(std::string_view sfnt) {
  const std::optional<std::string_view> maxp = FindSfntTable(sfnt, "maxp");
  return maxp.has_value() ? ReadU16(*maxp, 4) : std::nullopt;
}

std::optional<uint16_t> SfntEmbeddingFlags(std::string_view sfnt) {
  const std::optional<std::string_view> os2 = FindSfntTable(sfnt, "OS/2");
  return os2.has_value() ? ReadU16(*os2, 8) : std::nullopt;
}

std::optional<bool> SfntHasGlyphInstructions(std::string_view sfnt) {
  if (!FindSfntTable(sfnt, "glyf").has_value()) {
    return false;
  }
  const std::optional<GlyphLayout> layout = ReadGlyphLayout(sfnt);
  if (!layout.has_value()) {
    return std::nullopt;
  }
  for (size_t index = 0; index + 1 < layout->offsets.size(); ++index) {
    const std::string_view glyph =
        layout->glyf.substr(layout->offsets[index], layout->offsets[index + 1] -
                                                        layout->offsets[index]);
    if (glyph.empty()) {
      continue;
    }
    const std::optional<GlyphParts> parts = ParseGlyph(glyph);
    if (!parts.has_value()) {
      return std::nullopt;
    }
    if (parts->instruction_length != 0) {
      return true;
    }
  }
  return false;
}

std::optional<std::string> StripGlyphInstructions(std::string_view sfnt) {
  const std::optional<std::vector<TableRecord>> records = ReadSfntRecords(sfnt);
  if (!records.has_value()) {
    return std::nullopt;
  }
  if (!FindSfntTable(sfnt, "glyf").has_value()) {
    return std::string(sfnt);
  }
  const std::optional<GlyphLayout> layout = ReadGlyphLayout(sfnt);
  if (!layout.has_value()) {
    return std::nullopt;
  }
  std::string glyf;
  std::string loca;
  for (size_t index = 0; index + 1 < layout->offsets.size(); ++index) {
    AppendU32(loca, static_cast<uint32_t>(glyf.size()));
    const std::string_view glyph =
        layout->glyf.substr(layout->offsets[index], layout->offsets[index + 1] -
                                                        layout->offsets[index]);
    if (glyph.empty()) {
      continue;
    }
    const std::optional<GlyphParts> parts = ParseGlyph(glyph);
    if (!parts.has_value()) {
      return std::nullopt;
    }
    glyf.append(StripGlyph(glyph, *parts));
    while (glyf.size() % 4 != 0) {
      glyf.push_back('\0');
    }
  }
  AppendU32(loca, static_cast<uint32_t>(glyf.size()));
  std::vector<std::pair<std::string, std::string>> tables;
  for (const TableRecord& record : *records) {
    std::string body(sfnt.substr(record.offset, record.length));
    if (record.tag == "glyf") {
      body = glyf;
    } else if (record.tag == "loca") {
      body = loca;
    } else if (record.tag == "head" && body.size() >= 54) {
      body[50] = 0;
      body[51] = 1;
    }
    tables.emplace_back(record.tag, std::move(body));
  }
  return BuildSfnt(ReadU32(sfnt, 0).value_or(0), tables);
}

std::string BuildSfnt(
    uint32_t version,
    const std::vector<std::pair<std::string, std::string>>& tables) {
  std::vector<std::pair<std::string, std::string>> sorted = tables;
  std::ranges::sort(sorted, {}, &std::pair<std::string, std::string>::first);
  const size_t count = sorted.size();
  size_t entry_selector = 0;
  while ((size_t{2} << entry_selector) <= count) {
    ++entry_selector;
  }
  const size_t search_range = (size_t{1} << entry_selector) * 16;
  std::string out;
  AppendU32(out, version);
  AppendU16(out, static_cast<uint16_t>(count));
  AppendU16(out, static_cast<uint16_t>(search_range));
  AppendU16(out, static_cast<uint16_t>(entry_selector));
  AppendU16(out, static_cast<uint16_t>((count * 16) - search_range));
  const size_t offset = kSfntHeaderBytes + (count * kSfntRecordBytes);
  std::string body;
  for (const auto& [tag, data] : sorted) {
    out.append(tag);
    AppendU32(out, Checksum(data));
    AppendU32(out, static_cast<uint32_t>(offset + body.size()));
    AppendU32(out, static_cast<uint32_t>(data.size()));
    body.append(data);
    while (body.size() % 4 != 0) {
      body.push_back('\0');
    }
  }
  out.append(body);
  return out;
}

}
