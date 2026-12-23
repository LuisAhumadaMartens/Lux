#include "font_subsetter.h"

#include <hb-ot.h>
#include <hb-subset.h>
#include <hb.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/ascii.h"
#include "umbra/theme/theme_fonts.h"

namespace lux::theme_tool {
namespace {

namespace theme = umbra::theme;

constexpr std::array<hb_ot_name_id_t, 11> kKeptNameIds = {
    HB_OT_NAME_ID_COPYRIGHT,
    HB_OT_NAME_ID_FONT_FAMILY,
    HB_OT_NAME_ID_FONT_SUBFAMILY,
    HB_OT_NAME_ID_UNIQUE_ID,
    HB_OT_NAME_ID_FULL_NAME,
    HB_OT_NAME_ID_VERSION_STRING,
    HB_OT_NAME_ID_POSTSCRIPT_NAME,
    HB_OT_NAME_ID_LICENSE,
    HB_OT_NAME_ID_LICENSE_URL,
    HB_OT_NAME_ID_TYPOGRAPHIC_FAMILY,
    HB_OT_NAME_ID_TYPOGRAPHIC_SUBFAMILY};

constexpr unsigned int kEnglishLanguage = 0x0409;

struct BlobDeleter {
  void operator()(hb_blob_t* blob) const { hb_blob_destroy(blob); }
};
struct FaceDeleter {
  void operator()(hb_face_t* face) const { hb_face_destroy(face); }
};
struct InputDeleter {
  void operator()(hb_subset_input_t* input) const {
    hb_subset_input_destroy(input);
  }
};

using Blob = std::unique_ptr<hb_blob_t, BlobDeleter>;
using Face = std::unique_ptr<hb_face_t, FaceDeleter>;
using Input = std::unique_ptr<hb_subset_input_t, InputDeleter>;

Face OpenFace(std::string_view bytes) {
  const Blob blob(hb_blob_create(bytes.data(),
                                 static_cast<unsigned int>(bytes.size()),
                                 HB_MEMORY_MODE_READONLY, nullptr, nullptr));
  return Face(hb_face_create(blob.get(), 0));
}

std::string NameText(hb_face_t* face, const hb_ot_name_entry_t& entry) {
  const unsigned int size = hb_ot_name_get_utf8(
      face, entry.name_id, entry.language, nullptr, nullptr);
  std::string text(size + 1, '\0');
  unsigned int capacity = size + 1;
  hb_ot_name_get_utf8(face, entry.name_id, entry.language, &capacity,
                      text.data());
  text.resize(std::min<size_t>(capacity, size));
  return text;
}

std::string Squash(std::string_view text) {
  std::string out;
  for (const char value : text) {
    if (std::isalnum(static_cast<unsigned char>(value)) != 0) {
      out.push_back(absl::ascii_tolower(value));
    }
  }
  return out;
}

struct Quote {
  std::string_view open;
  std::string_view close;
};

constexpr std::array<Quote, 4> kQuotes = {
    Quote{.open = "\"", .close = "\""}, Quote{.open = "'", .close = "'"},
    Quote{.open = "\xE2\x80\x9C", .close = "\xE2\x80\x9D"},
    Quote{.open = "\xE2\x80\x98", .close = "\xE2\x80\x99"}};

std::string ToLower(std::string_view text) {
  std::string lower(text);
  absl::AsciiStrToLower(&lower);
  return lower;
}

}

std::vector<std::string> ReservedFontNames(std::string_view copyright_text) {
  std::vector<std::string> names;
  const std::string lower = ToLower(copyright_text);
  size_t cursor = lower.find("reserved font name");
  if (cursor == std::string::npos) {
    return names;
  }
  cursor += std::string_view("reserved font name").size();
  while (cursor < copyright_text.size()) {
    const std::string_view rest = copyright_text.substr(cursor);
    size_t best = std::string_view::npos;
    const Quote* chosen = nullptr;
    for (const Quote& quote : kQuotes) {
      const size_t at = rest.find(quote.open);
      if (at < best) {
        best = at;
        chosen = &quote;
      }
    }
    if (chosen == nullptr) {
      break;
    }
    const size_t start = best + chosen->open.size();
    const size_t end = rest.find(chosen->close, start);
    if (end == std::string_view::npos) {
      break;
    }
    const std::string_view name = rest.substr(start, end - start);
    if (!name.empty()) {
      names.emplace_back(name);
    }
    cursor += end + chosen->close.size();
  }
  return names;
}

namespace {

std::vector<std::string> ReservedNamesInUse(hb_face_t* face) {
  unsigned int count = 0;
  const hb_ot_name_entry_t* entries = hb_ot_name_list_names(face, &count);
  std::set<std::string> reserved;
  std::vector<std::string> in_use_texts;
  for (const hb_ot_name_entry_t& entry : std::span(entries, count)) {
    if (entry.name_id == HB_OT_NAME_ID_COPYRIGHT ||
        entry.name_id == HB_OT_NAME_ID_LICENSE) {
      for (std::string& name : ReservedFontNames(NameText(face, entry))) {
        reserved.insert(std::move(name));
      }
    } else if (entry.name_id == HB_OT_NAME_ID_FONT_FAMILY ||
               entry.name_id == HB_OT_NAME_ID_FULL_NAME ||
               entry.name_id == HB_OT_NAME_ID_POSTSCRIPT_NAME ||
               entry.name_id == HB_OT_NAME_ID_TYPOGRAPHIC_FAMILY) {
      in_use_texts.push_back(Squash(NameText(face, entry)));
    }
  }
  std::vector<std::string> result;
  for (const std::string& name : reserved) {
    const std::string squashed = Squash(name);
    const bool used =
        !squashed.empty() &&
        std::ranges::any_of(in_use_texts, [&](const std::string& text) {
          return text.find(squashed) != std::string::npos;
        });
    if (used) {
      result.push_back(name);
    }
  }
  return result;
}

bool ValidTag(const std::string& feature) { return feature.size() == 4; }

}

theme::FontSubsetOutcome SubsetFont(std::string_view sfnt,
                                    const theme::FontSubsetRequest& request) {
  theme::FontSubsetOutcome outcome;
  const Face source = OpenFace(sfnt);
  const Input input(hb_subset_input_create_or_fail());
  if (source == nullptr || input == nullptr) {
    outcome.message = "the subsetter could not read the face";
    return outcome;
  }
  hb_set_t* unicodes = hb_subset_input_unicode_set(input.get());
  for (const theme::CodepointRange& range : request.ranges) {
    hb_set_add_range(unicodes, range.first, range.last);
  }
  hb_set_t* features =
      hb_subset_input_set(input.get(), HB_SUBSET_SETS_LAYOUT_FEATURE_TAG);
  for (const std::string& feature : request.features) {
    if (ValidTag(feature)) {
      hb_set_add(features,
                 HB_TAG(feature[0], feature[1], feature[2], feature[3]));
    }
  }
  hb_set_t* names = hb_subset_input_set(input.get(), HB_SUBSET_SETS_NAME_ID);
  for (const hb_ot_name_id_t id : kKeptNameIds) {
    hb_set_add(names, id);
  }
  hb_set_add(hb_subset_input_set(input.get(), HB_SUBSET_SETS_NAME_LANG_ID),
             kEnglishLanguage);
  hb_subset_input_set_flags(input.get(), HB_SUBSET_FLAGS_NO_HINTING);
  const Face subset(hb_subset_or_fail(source.get(), input.get()));
  if (subset == nullptr) {
    outcome.message = "the subsetter could not subset the face";
    return outcome;
  }
  const Blob blob(hb_face_reference_blob(subset.get()));
  unsigned int length = 0;
  const char* data = hb_blob_get_data(blob.get(), &length);
  if (data == nullptr || length == 0) {
    outcome.message = "the subset face is empty";
    return outcome;
  }
  outcome.bytes.assign(data, length);
  outcome.reserved_names = ReservedNamesInUse(subset.get());
  outcome.ok = true;
  return outcome;
}

}
