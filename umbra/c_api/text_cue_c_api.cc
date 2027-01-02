#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"
#include "umbra/c_api/player_bridge.h"
#include "umbra/player/text_cue_id_allocator.h"
#include "umbra/player/text_track.h"

namespace {

constexpr uint32_t kCueFlags =
    LUX_STYLED_CUE_SNAP_TO_LINES | LUX_STYLED_CUE_LINE_AUTO |
    LUX_STYLED_CUE_VERTICAL | LUX_STYLED_CUE_SIZE_IS_REGION_EXTENT |
    LUX_STYLED_CUE_RIGHT_TO_LEFT | LUX_STYLED_CUE_CONSTRAIN_SIZE_TO_ANCHOR |
    LUX_STYLED_CUE_ASSIGN_ID | LUX_STYLED_CUE_VERTICAL_GROWING_RIGHT;
constexpr uint32_t kRunFlags =
    LUX_STYLED_RUN_HAS_TIMESTAMP | LUX_STYLED_RUN_BOLD | LUX_STYLED_RUN_ITALIC |
    LUX_STYLED_RUN_UNDERLINE | LUX_STYLED_RUN_HAS_FOREGROUND_COLOR |
    LUX_STYLED_RUN_HAS_BACKGROUND_COLOR | LUX_STYLED_RUN_HAS_EMPHASIS_COLOR;
constexpr std::size_t kCueSizeBeforeShear =
    offsetof(lux_styled_cue, shear_percent);
constexpr std::size_t kRunSizeBeforeEmphasis =
    offsetof(lux_styled_run, emphasis_style);
constexpr double kMaxShearPercent = 100.0;
constexpr uint32_t kBitmapFlags =
    LUX_BITMAP_CUE_HAS_REGION | LUX_BITMAP_CUE_ASSIGN_ID;

std::size_t RunRecordSize(std::size_t stride) {
  return stride >= sizeof(lux_styled_run) ? sizeof(lux_styled_run)
                                          : kRunSizeBeforeEmphasis;
}

uint32_t Flag(bool value, uint32_t flag) { return value ? flag : 0U; }

class DataReader {
 public:
  explicit DataReader(std::span<const uint8_t> data) : remaining_(data) {}

  [[nodiscard]] bool ReadString(uint32_t size, std::string* output) {
    if (size > remaining_.size()) {
      return false;
    }
    output->resize(size);
    if (size != 0) {
      std::memcpy(output->data(), remaining_.data(), size);
    }
    remaining_ = remaining_.subspan(size);
    return true;
  }

  [[nodiscard]] bool ReadPrefixedString(std::string* output) {
    uint32_t size = 0;
    if (remaining_.size() < sizeof(size)) {
      return false;
    }
    std::memcpy(&size, remaining_.data(), sizeof(size));
    remaining_ = remaining_.subspan(sizeof(size));
    return ReadString(size, output);
  }

  [[nodiscard]] bool Empty() const { return remaining_.empty(); }

 private:
  std::span<const uint8_t> remaining_;
};

class DataWriter {
 public:
  explicit DataWriter(std::span<uint8_t> data) : remaining_(data) {}

  void WriteString(std::string_view text) {
    if (!text.empty()) {
      std::memcpy(remaining_.data(), text.data(), text.size());
      remaining_ = remaining_.subspan(text.size());
    }
  }

  void WritePrefixedString(std::string_view text) {
    const auto size = static_cast<uint32_t>(text.size());
    std::memcpy(remaining_.data(), &size, sizeof(size));
    remaining_ = remaining_.subspan(sizeof(size));
    WriteString(text);
  }

 private:
  std::span<uint8_t> remaining_;
};

class SizeCounter {
 public:
  void Add(std::size_t size) {
    if (size > std::numeric_limits<uint32_t>::max() ||
        size > std::numeric_limits<std::size_t>::max() - total_) {
      valid_ = false;
      return;
    }
    total_ += size;
  }

  [[nodiscard]] bool Valid() const { return valid_; }
  [[nodiscard]] std::size_t Total() const { return total_; }

 private:
  std::size_t total_ = 0;
  bool valid_ = true;
};

bool DecodeRun(const lux_styled_run& input, DataReader& reader,
               umbra::player::StyledTextRun* output) {
  if ((input.flags & ~kRunFlags) != 0 || input.reserved != 0 ||
      input.emphasis_style > LUX_TEXT_EMPHASIS_STYLE_OPEN ||
      input.emphasis_symbol > LUX_TEXT_EMPHASIS_SYMBOL_SESAME ||
      input.emphasis_position > LUX_TEXT_EMPHASIS_POSITION_AFTER ||
      !reader.ReadString(input.text_size, &output->text) ||
      !reader.ReadString(input.voice_size, &output->voice) ||
      !reader.ReadString(input.language_size, &output->language) ||
      !reader.ReadString(input.font_family_size, &output->font_family) ||
      !reader.ReadString(input.color_size, &output->color)) {
    return false;
  }
  for (uint32_t index = 0; index < input.class_count; ++index) {
    std::string name;
    if (!reader.ReadPrefixedString(&name)) {
      return false;
    }
    output->classes.push_back(std::move(name));
  }
  output->timestamp = input.timestamp;
  output->has_timestamp = (input.flags & LUX_STYLED_RUN_HAS_TIMESTAMP) != 0;
  output->bold = (input.flags & LUX_STYLED_RUN_BOLD) != 0;
  output->italic = (input.flags & LUX_STYLED_RUN_ITALIC) != 0;
  output->underline = (input.flags & LUX_STYLED_RUN_UNDERLINE) != 0;
  output->font_size = input.font_size;
  output->foreground_argb = input.foreground_argb;
  output->has_foreground_color =
      (input.flags & LUX_STYLED_RUN_HAS_FOREGROUND_COLOR) != 0;
  output->background_argb = input.background_argb;
  output->has_background_color =
      (input.flags & LUX_STYLED_RUN_HAS_BACKGROUND_COLOR) != 0;
  output->emphasis.style =
      static_cast<umbra::player::TextEmphasisStyle>(input.emphasis_style);
  output->emphasis.symbol =
      static_cast<umbra::player::TextEmphasisSymbol>(input.emphasis_symbol);
  output->emphasis.position =
      static_cast<umbra::player::TextEmphasisPosition>(input.emphasis_position);
  output->emphasis.color_argb = input.emphasis_argb;
  output->emphasis.has_color =
      (input.flags & LUX_STYLED_RUN_HAS_EMPHASIS_COLOR) != 0;
  return true;
}

bool DecodeCue(const lux_styled_cue& input, const lux_styled_run* runs,
               std::span<const uint8_t> data, umbra::player::TextCue* output) {
  DataReader reader(data);
  if (!reader.ReadString(input.region_size, &output->region) ||
      !reader.ReadString(input.alignment_size, &output->alignment) ||
      !reader.ReadString(input.position_alignment_size,
                         &output->position_alignment) ||
      !reader.ReadString(input.line_alignment_size, &output->line_alignment) ||
      !reader.ReadString(input.ruby_annotation_size,
                         &output->ruby_annotation)) {
    return false;
  }
  if (input.run_count != 0) {
    const std::size_t stride = input.run_struct_size;
    if (input.run_count > std::numeric_limits<std::size_t>::max() / stride) {
      return false;
    }
    const std::span<const std::byte> bytes =
        std::as_bytes(std::span<const lux_styled_run>(runs, 1));
    const std::span<const std::byte> records(bytes.data(),
                                             stride * input.run_count);
    for (uint32_t index = 0; index < input.run_count; ++index) {
      lux_styled_run run{};
      const std::size_t record_size = RunRecordSize(stride);
      std::memcpy(&run, records.subspan(stride * index, record_size).data(),
                  record_size);
      umbra::player::StyledTextRun value;
      if (!DecodeRun(run, reader, &value)) {
        return false;
      }
      output->runs.push_back(std::move(value));
    }
  }
  if (!reader.Empty()) {
    return false;
  }
  output->id = input.id;
  output->start_time = input.start_time;
  output->end_time = input.end_time;
  output->line = input.line;
  output->position = input.position;
  output->size = input.size;
  output->snap_to_lines = (input.flags & LUX_STYLED_CUE_SNAP_TO_LINES) != 0;
  output->line_auto = (input.flags & LUX_STYLED_CUE_LINE_AUTO) != 0;
  output->fade_in_seconds = input.fade_in_seconds;
  output->fade_out_seconds = input.fade_out_seconds;
  output->vertical = (input.flags & LUX_STYLED_CUE_VERTICAL) != 0;
  output->vertical_growing_right =
      (input.flags & LUX_STYLED_CUE_VERTICAL_GROWING_RIGHT) != 0;
  output->size_is_region_extent =
      (input.flags & LUX_STYLED_CUE_SIZE_IS_REGION_EXTENT) != 0;
  output->right_to_left = (input.flags & LUX_STYLED_CUE_RIGHT_TO_LEFT) != 0;
  output->ass_placement =
      static_cast<umbra::player::AssCuePlacement>(input.ass_placement);
  output->ass_script_height = input.ass_script_height;
  output->constrain_size_to_anchor =
      (input.flags & LUX_STYLED_CUE_CONSTRAIN_SIZE_TO_ANCHOR) != 0;
  if (input.struct_size >= sizeof(input)) {
    if (!std::isfinite(input.shear_percent) ||
        std::abs(input.shear_percent) > kMaxShearPercent) {
      return false;
    }
    output->shear_percent = input.shear_percent;
  }
  return true;
}

bool MeasureData(const umbra::player::TextCue& cue, std::size_t* data_size) {
  SizeCounter counter;
  counter.Add(cue.region.size());
  counter.Add(cue.alignment.size());
  counter.Add(cue.position_alignment.size());
  counter.Add(cue.line_alignment.size());
  counter.Add(cue.ruby_annotation.size());
  bool counts_fit = cue.runs.size() <= std::numeric_limits<uint32_t>::max();
  for (const umbra::player::StyledTextRun& run : cue.runs) {
    counter.Add(run.text.size());
    counter.Add(run.voice.size());
    counter.Add(run.language.size());
    counter.Add(run.font_family.size());
    counter.Add(run.color.size());
    counts_fit = counts_fit &&
                 run.classes.size() <= std::numeric_limits<uint32_t>::max();
    for (const std::string& name : run.classes) {
      counter.Add(sizeof(uint32_t));
      counter.Add(name.size());
    }
  }
  *data_size = counter.Total();
  return counter.Valid() && counts_fit;
}

void EncodeHeader(const umbra::player::TextCue& cue, lux_styled_cue* output) {
  output->flags =
      Flag(cue.snap_to_lines, LUX_STYLED_CUE_SNAP_TO_LINES) |
      Flag(cue.line_auto, LUX_STYLED_CUE_LINE_AUTO) |
      Flag(cue.vertical, LUX_STYLED_CUE_VERTICAL) |
      Flag(cue.vertical_growing_right, LUX_STYLED_CUE_VERTICAL_GROWING_RIGHT) |
      Flag(cue.size_is_region_extent, LUX_STYLED_CUE_SIZE_IS_REGION_EXTENT) |
      Flag(cue.right_to_left, LUX_STYLED_CUE_RIGHT_TO_LEFT) |
      Flag(cue.constrain_size_to_anchor,
           LUX_STYLED_CUE_CONSTRAIN_SIZE_TO_ANCHOR);
  output->id = cue.id;
  output->start_time = cue.start_time;
  output->end_time = cue.end_time;
  output->line = cue.line;
  output->position = cue.position;
  output->size = cue.size;
  output->fade_in_seconds = cue.fade_in_seconds;
  output->fade_out_seconds = cue.fade_out_seconds;
  output->ass_script_height = cue.ass_script_height;
  output->ass_placement = static_cast<uint32_t>(cue.ass_placement);
  output->run_count = static_cast<uint32_t>(cue.runs.size());
  output->region_size = static_cast<uint32_t>(cue.region.size());
  output->alignment_size = static_cast<uint32_t>(cue.alignment.size());
  output->position_alignment_size =
      static_cast<uint32_t>(cue.position_alignment.size());
  output->line_alignment_size =
      static_cast<uint32_t>(cue.line_alignment.size());
  output->ruby_annotation_size =
      static_cast<uint32_t>(cue.ruby_annotation.size());
  if (output->struct_size >= sizeof(*output)) {
    output->shear_percent = cue.shear_percent;
  }
}

lux_styled_run EncodeRun(const umbra::player::StyledTextRun& run) {
  lux_styled_run output{};
  output.flags =
      Flag(run.has_timestamp, LUX_STYLED_RUN_HAS_TIMESTAMP) |
      Flag(run.bold, LUX_STYLED_RUN_BOLD) |
      Flag(run.italic, LUX_STYLED_RUN_ITALIC) |
      Flag(run.underline, LUX_STYLED_RUN_UNDERLINE) |
      Flag(run.has_foreground_color, LUX_STYLED_RUN_HAS_FOREGROUND_COLOR) |
      Flag(run.has_background_color, LUX_STYLED_RUN_HAS_BACKGROUND_COLOR) |
      Flag(run.emphasis.has_color, LUX_STYLED_RUN_HAS_EMPHASIS_COLOR);
  output.emphasis_style = static_cast<uint32_t>(run.emphasis.style);
  output.emphasis_symbol = static_cast<uint32_t>(run.emphasis.symbol);
  output.emphasis_position = static_cast<uint32_t>(run.emphasis.position);
  output.emphasis_argb = run.emphasis.color_argb;
  output.foreground_argb = run.foreground_argb;
  output.background_argb = run.background_argb;
  output.timestamp = run.timestamp;
  output.font_size = run.font_size;
  output.text_size = static_cast<uint32_t>(run.text.size());
  output.voice_size = static_cast<uint32_t>(run.voice.size());
  output.language_size = static_cast<uint32_t>(run.language.size());
  output.font_family_size = static_cast<uint32_t>(run.font_family.size());
  output.color_size = static_cast<uint32_t>(run.color.size());
  output.class_count = static_cast<uint32_t>(run.classes.size());
  return output;
}

void EncodeBody(const umbra::player::TextCue& cue, std::size_t stride,
                lux_styled_run* runs, std::span<uint8_t> data) {
  DataWriter writer(data);
  writer.WriteString(cue.region);
  writer.WriteString(cue.alignment);
  writer.WriteString(cue.position_alignment);
  writer.WriteString(cue.line_alignment);
  writer.WriteString(cue.ruby_annotation);
  if (cue.runs.empty()) {
    return;
  }
  const std::span<std::byte> bytes =
      std::as_writable_bytes(std::span<lux_styled_run>(runs, 1));
  const std::span<std::byte> records(bytes.data(), stride * cue.runs.size());
  for (std::size_t index = 0; index < cue.runs.size(); ++index) {
    const umbra::player::StyledTextRun& run = cue.runs[index];
    lux_styled_run record = EncodeRun(run);
    const std::size_t record_size = RunRecordSize(stride);
    if (record_size < sizeof(record)) {
      record.flags &= ~static_cast<uint32_t>(LUX_STYLED_RUN_HAS_EMPHASIS_COLOR);
    }
    std::memcpy(records.subspan(stride * index, record_size).data(), &record,
                record_size);
    writer.WriteString(run.text);
    writer.WriteString(run.voice);
    writer.WriteString(run.language);
    writer.WriteString(run.font_family);
    writer.WriteString(run.color);
    for (const std::string& name : run.classes) {
      writer.WritePrefixedString(name);
    }
  }
}

bool RgbaSizeMatches(uint32_t width, uint32_t height, std::size_t rgba_size) {
  if (width == 0 || height == 0) {
    return false;
  }
  const uint64_t pixels = static_cast<uint64_t>(width) * height;
  return pixels <= std::numeric_limits<uint64_t>::max() / 4U &&
         pixels * 4U == rgba_size;
}

}

extern "C" {

lux_status lux_text_track_cue_count(lux_track_handle track, size_t* count) {
  std::shared_ptr<umbra::player::TextTrack> value;
  if (const lux_status status =
          umbra::c_api::internal::AcquireTextTrack(track, &value);
      status != LUX_STATUS_OK) {
    return status;
  }
  if (count == nullptr) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  *count = value->CueCount();
  return LUX_STATUS_OK;
}

lux_status lux_text_track_cue_at(lux_track_handle track, size_t index,
                                 lux_styled_cue* cue, lux_styled_run* runs,
                                 size_t* run_capacity, uint8_t* data,
                                 size_t* data_size) {
  std::shared_ptr<umbra::player::TextTrack> value;
  if (const lux_status status =
          umbra::c_api::internal::AcquireTextTrack(track, &value);
      status != LUX_STATUS_OK) {
    return status;
  }
  if (cue == nullptr || cue->struct_size < kCueSizeBeforeShear ||
      run_capacity == nullptr || data_size == nullptr ||
      (runs == nullptr && *run_capacity != 0) ||
      (data == nullptr && *data_size != 0) ||
      (*run_capacity != 0 && cue->run_struct_size < kRunSizeBeforeEmphasis)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  const umbra::player::TextCue* found = value->CueAt(index);
  if (found == nullptr) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  std::size_t required = 0;
  if (!MeasureData(*found, &required)) {
    return LUX_STATUS_UNSUPPORTED;
  }
  const std::size_t runs_available = *run_capacity;
  const std::size_t data_available = *data_size;
  *run_capacity = found->runs.size();
  *data_size = required;
  EncodeHeader(*found, cue);
  if (runs_available < found->runs.size() || data_available < required) {
    return LUX_STATUS_BUFFER_TOO_SMALL;
  }
  EncodeBody(*found, cue->run_struct_size, runs,
             std::span<uint8_t>(data, required));
  return LUX_STATUS_OK;
}

lux_status lux_text_track_add_cue(lux_track_handle track,
                                  const lux_styled_cue* cue,
                                  const lux_styled_run* runs,
                                  const uint8_t* data, size_t data_size,
                                  uint64_t* id, uint8_t* added) {
  std::shared_ptr<umbra::player::TextTrack> value;
  if (const lux_status status =
          umbra::c_api::internal::AcquireTextTrack(track, &value);
      status != LUX_STATUS_OK) {
    return status;
  }
  if (cue == nullptr || added == nullptr ||
      cue->struct_size < kCueSizeBeforeShear ||
      (cue->flags & ~kCueFlags) != 0 ||
      cue->ass_placement > LUX_ASS_CUE_PLACEMENT_POSITIONED ||
      (cue->run_count != 0 &&
       (runs == nullptr || cue->run_struct_size < kRunSizeBeforeEmphasis)) ||
      (data == nullptr && data_size != 0)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  if (data_size > value->MemoryBudgetBytes()) {
    *added = 0;
    if (id != nullptr) {
      *id = 0;
    }
    return LUX_STATUS_OK;
  }
  umbra::player::TextCue decoded;
  if (!DecodeCue(*cue, runs, std::span<const uint8_t>(data, data_size),
                 &decoded)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  uint64_t assigned = cue->id;
  const bool accepted =
      (cue->flags & LUX_STYLED_CUE_ASSIGN_ID) != 0
          ? umbra::player::internal::TextTrackCueIdAllocator::Add(
                *value, std::move(decoded), &assigned)
          : value->AddCue(std::move(decoded));
  *added = accepted ? 1 : 0;
  if (id != nullptr) {
    *id = accepted ? assigned : 0;
  }
  return LUX_STATUS_OK;
}

lux_status lux_text_track_add_bitmap_cue(lux_track_handle track,
                                         const lux_bitmap_cue* cue,
                                         const uint8_t* rgba, size_t rgba_size,
                                         uint64_t* id, uint8_t* added) {
  std::shared_ptr<umbra::player::TextTrack> value;
  if (const lux_status status =
          umbra::c_api::internal::AcquireTextTrack(track, &value);
      status != LUX_STATUS_OK) {
    return status;
  }
  if (cue == nullptr || added == nullptr ||
      cue->struct_size < sizeof(lux_bitmap_cue) ||
      (cue->flags & ~kBitmapFlags) != 0 || rgba == nullptr ||
      !RgbaSizeMatches(cue->width, cue->height, rgba_size)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  if (rgba_size > value->MemoryBudgetBytes()) {
    *added = 0;
    if (id != nullptr) {
      *id = 0;
    }
    return LUX_STATUS_OK;
  }
  umbra::player::BitmapCue decoded;
  decoded.id = cue->id;
  decoded.start_time = cue->start_time;
  decoded.end_time = cue->end_time;
  const std::span<const uint8_t> pixels(rgba, rgba_size);
  decoded.rgba.assign(pixels.begin(), pixels.end());
  decoded.width = cue->width;
  decoded.height = cue->height;
  decoded.has_region = (cue->flags & LUX_BITMAP_CUE_HAS_REGION) != 0;
  decoded.region_x_percent = cue->region_x_percent;
  decoded.region_y_percent = cue->region_y_percent;
  decoded.region_width_percent = cue->region_width_percent;
  decoded.region_height_percent = cue->region_height_percent;
  uint64_t assigned = cue->id;
  const bool accepted =
      (cue->flags & LUX_BITMAP_CUE_ASSIGN_ID) != 0
          ? umbra::player::internal::TextTrackCueIdAllocator::Add(
                *value, std::move(decoded), &assigned)
          : value->AddBitmapCue(std::move(decoded));
  *added = accepted ? 1 : 0;
  if (id != nullptr) {
    *id = accepted ? assigned : 0;
  }
  return LUX_STATUS_OK;
}

lux_status lux_text_track_remove_cue(lux_track_handle track, uint64_t id) {
  std::shared_ptr<umbra::player::TextTrack> value;
  if (const lux_status status =
          umbra::c_api::internal::AcquireTextTrack(track, &value);
      status != LUX_STATUS_OK) {
    return status;
  }
  value->RemoveCue(id);
  return LUX_STATUS_OK;
}
}
