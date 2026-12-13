#include "umbra/text/png_decoder.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/status.h"
#include "umbra/base/url_redactor.h"

namespace umbra::text {
namespace {

absl::Status Invalid(std::string reason) {
  return base::MakeError(base::ErrorCode::kMediaCorrupt, base::UrlRedactor{},
                         {{"reason", std::move(reason)}});
}

constexpr std::array<std::uint8_t, 8> kSignatureStorage{0x89, 0x50, 0x4E, 0x47,
                                                        0x0D, 0x0A, 0x1A, 0x0A};
constexpr std::span<const std::uint8_t> kSignature(kSignatureStorage);
constexpr std::size_t kMaxBits = 15;
constexpr std::size_t kFixedLiteralCodes = 288;
constexpr std::size_t kMaxLiteralCodes = 286;
constexpr std::size_t kMaxDistanceCodes = 30;

constexpr std::array<std::uint32_t, 256> MakeCrcTable() {
  std::array<std::uint32_t, 256> table{};
  std::uint32_t index = 0;
  for (std::uint32_t& entry : table) {
    std::uint32_t value = index++;
    for (int bit = 0; bit < 8; ++bit) {
      value = (value & 1U) != 0 ? (0xEDB88320U ^ (value >> 1)) : (value >> 1);
    }
    entry = value;
  }
  return table;
}

constexpr std::array<std::uint32_t, 256> kCrcStorage = MakeCrcTable();
constexpr std::span<const std::uint32_t> kCrcTable(kCrcStorage);

std::uint32_t Crc32(std::span<const std::uint8_t> bytes) {
  std::uint32_t value = 0xFFFFFFFFU;
  for (const std::uint8_t byte : bytes) {
    value = kCrcTable[(value ^ byte) & 0xFFU] ^ (value >> 8);
  }
  return value ^ 0xFFFFFFFFU;
}

std::uint32_t Adler32(std::span<const std::uint8_t> bytes) {
  constexpr std::uint32_t kModulus = 65521;
  std::uint32_t low = 1;
  std::uint32_t high = 0;
  for (const std::uint8_t byte : bytes) {
    low = (low + byte) % kModulus;
    high = (high + low) % kModulus;
  }
  return (high << 16) | low;
}

std::uint32_t ReadBigEndian32(std::span<const std::uint8_t> bytes) {
  return (static_cast<std::uint32_t>(bytes[0]) << 24) |
         (static_cast<std::uint32_t>(bytes[1]) << 16) |
         (static_cast<std::uint32_t>(bytes[2]) << 8) |
         static_cast<std::uint32_t>(bytes[3]);
}

struct Huffman {
  Huffman() : count(kMaxBits + 1, 0), symbol(kFixedLiteralCodes, 0) {}

  std::vector<std::uint16_t> count;
  std::vector<std::uint16_t> symbol;
};

bool BuildHuffman(std::span<const std::uint8_t> lengths, Huffman* table) {
  std::ranges::fill(table->count, 0);
  for (const std::uint8_t length : lengths) {
    ++table->count[length];
  }
  int left = 1;
  for (std::size_t length = 1; length <= kMaxBits; ++length) {
    left = (left << 1) - table->count[length];
    if (left < 0) {
      return false;
    }
  }
  std::vector<std::uint16_t> offsets(kMaxBits + 2, 0);
  for (std::size_t length = 1; length <= kMaxBits; ++length) {
    offsets[length + 1] =
        static_cast<std::uint16_t>(offsets[length] + table->count[length]);
  }
  for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
    if (lengths[symbol] != 0) {
      table->symbol[offsets[lengths[symbol]]++] =
          static_cast<std::uint16_t>(symbol);
    }
  }
  return true;
}

constexpr std::array<std::uint16_t, 29> kLengthBaseStorage{
    3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
    31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::span<const std::uint16_t> kLengthBase(kLengthBaseStorage);
constexpr std::array<std::uint8_t, 29> kLengthExtraStorage{
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
    2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::span<const std::uint8_t> kLengthExtra(kLengthExtraStorage);
constexpr std::array<std::uint16_t, 30> kDistanceBaseStorage{
    1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
    33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
    1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::span<const std::uint16_t> kDistanceBase(kDistanceBaseStorage);
constexpr std::array<std::uint8_t, 30> kDistanceExtraStorage{
    0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr std::span<const std::uint8_t> kDistanceExtra(kDistanceExtraStorage);
constexpr std::array<std::uint8_t, 19> kCodeLengthOrderStorage{
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
constexpr std::span<const std::uint8_t> kCodeLengthOrder(
    kCodeLengthOrderStorage);

class Inflater {
 public:
  Inflater(std::span<const std::uint8_t> input, std::size_t output_limit)
      : input_(input), output_limit_(output_limit) {}

  absl::StatusOr<std::vector<std::uint8_t>> Run() {
    output_.reserve(std::min<std::size_t>(output_limit_, 1U << 20));
    bool last = false;
    while (!last) {
      const auto header = Bits(3);
      if (!header.has_value()) {
        return Invalid("PNG deflate stream is truncated");
      }
      last = (*header & 1U) != 0;
      absl::Status status = Block(*header >> 1);
      if (!status.ok()) {
        return status;
      }
    }
    return std::move(output_);
  }

  [[nodiscard]] std::size_t Consumed() const {
    return bit_position_ == 0 ? position_ : position_ + 1;
  }

 private:
  absl::Status Block(std::uint32_t type) {
    switch (type) {
      case 0:
        return Stored();
      case 1:
        return Fixed();
      case 2:
        return Dynamic();
      default:
        return Invalid("PNG deflate block type is invalid");
    }
  }

  std::optional<std::uint32_t> Bits(std::size_t count) {
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < count; ++index) {
      if (position_ >= input_.size()) {
        return std::nullopt;
      }
      const std::uint32_t bit =
          (static_cast<std::uint32_t>(input_[position_]) >> bit_position_) & 1U;
      value |= bit << index;
      if (++bit_position_ == 8) {
        bit_position_ = 0;
        ++position_;
      }
    }
    return value;
  }

  std::optional<std::size_t> Decode(const Huffman& table) {
    std::size_t code = 0;
    std::size_t first = 0;
    std::size_t index = 0;
    for (std::size_t length = 1; length <= kMaxBits; ++length) {
      const auto bit = Bits(1);
      if (!bit.has_value()) {
        return std::nullopt;
      }
      code |= *bit;
      const std::size_t count = table.count[length];
      if (code < first + count) {
        return table.symbol[index + (code - first)];
      }
      index += count;
      first = (first + count) << 1;
      code <<= 1;
    }
    return std::nullopt;
  }

  absl::Status Stored() {
    if (bit_position_ != 0) {
      bit_position_ = 0;
      ++position_;
    }
    if (input_.size() - std::min(position_, input_.size()) < 4) {
      return Invalid("PNG stored block is truncated");
    }
    const auto header = input_.subspan(position_, 4);
    const std::size_t length = static_cast<std::size_t>(header[0]) |
                               (static_cast<std::size_t>(header[1]) << 8);
    const std::size_t complement = static_cast<std::size_t>(header[2]) |
                                   (static_cast<std::size_t>(header[3]) << 8);
    position_ += 4;
    if ((length ^ 0xFFFFU) != complement) {
      return Invalid("PNG stored block length check failed");
    }
    if (input_.size() - position_ < length) {
      return Invalid("PNG stored block is truncated");
    }
    if (output_limit_ - output_.size() < length) {
      return Invalid("PNG image data exceeds the expected size");
    }
    const auto body = input_.subspan(position_, length);
    output_.insert(output_.end(), body.begin(), body.end());
    position_ += length;
    return absl::OkStatus();
  }

  absl::Status Fixed() {
    std::vector<std::uint8_t> lengths(kFixedLiteralCodes, 8);
    std::fill(lengths.begin() + 144, lengths.begin() + 256, 9);
    std::fill(lengths.begin() + 256, lengths.begin() + 280, 7);
    Huffman literals;
    Huffman distances;
    BuildHuffman(lengths, &literals);
    BuildHuffman(std::vector<std::uint8_t>(kMaxDistanceCodes, 5), &distances);
    return Codes(literals, distances);
  }

  absl::Status ReadCodeLengths(const Huffman& length_table,
                               std::vector<std::uint8_t>* lengths) {
    const std::size_t total = lengths->size();
    std::size_t index = 0;
    while (index < total) {
      const auto symbol = Decode(length_table);
      if (!symbol.has_value()) {
        return Invalid("PNG code length symbol is invalid");
      }
      if (*symbol < 16) {
        (*lengths)[index++] = static_cast<std::uint8_t>(*symbol);
        continue;
      }
      std::uint8_t value = 0;
      std::size_t extra_bits = 7;
      std::uint32_t base = 11;
      if (*symbol == 16) {
        if (index == 0) {
          return Invalid("PNG code length repeat has no previous length");
        }
        value = (*lengths)[index - 1];
        extra_bits = 2;
        base = 3;
      } else if (*symbol == 17) {
        extra_bits = 3;
        base = 3;
      }
      const auto extra = Bits(extra_bits);
      if (!extra.has_value()) {
        return Invalid("PNG deflate stream is truncated");
      }
      const std::size_t repeat = base + *extra;
      if (repeat > total - index) {
        return Invalid("PNG code length repeat overflows");
      }
      std::fill_n(lengths->begin() + static_cast<std::ptrdiff_t>(index), repeat,
                  value);
      index += repeat;
    }
    return absl::OkStatus();
  }

  absl::Status Dynamic() {
    const auto literal_count = Bits(5);
    const auto distance_count = Bits(5);
    const auto code_length_count = Bits(4);
    if (!literal_count.has_value() || !distance_count.has_value() ||
        !code_length_count.has_value()) {
      return Invalid("PNG deflate stream is truncated");
    }
    const std::size_t literals_total = *literal_count + 257U;
    const std::size_t distances_total = *distance_count + 1U;
    if (literals_total > kMaxLiteralCodes ||
        distances_total > kMaxDistanceCodes) {
      return Invalid("PNG dynamic block has too many codes");
    }
    std::vector<std::uint8_t> code_lengths(kCodeLengthOrder.size(), 0);
    for (std::size_t index = 0; index < *code_length_count + 4U; ++index) {
      const auto value = Bits(3);
      if (!value.has_value()) {
        return Invalid("PNG deflate stream is truncated");
      }
      code_lengths[kCodeLengthOrder[index]] = static_cast<std::uint8_t>(*value);
    }
    Huffman length_table;
    if (!BuildHuffman(code_lengths, &length_table)) {
      return Invalid("PNG code length table is invalid");
    }
    std::vector<std::uint8_t> lengths(literals_total + distances_total, 0);
    absl::Status status = ReadCodeLengths(length_table, &lengths);
    if (!status.ok()) {
      return status;
    }
    if (lengths[256] == 0) {
      return Invalid("PNG block has no end code");
    }
    Huffman literals;
    Huffman distances;
    const std::span<const std::uint8_t> all(lengths);
    if (!BuildHuffman(all.first(literals_total), &literals) ||
        !BuildHuffman(all.subspan(literals_total), &distances)) {
      return Invalid("PNG code table is over-subscribed");
    }
    return Codes(literals, distances);
  }

  absl::Status Match(std::size_t symbol, const Huffman& distances) {
    const std::size_t length_index = symbol - 257;
    if (length_index >= kLengthBase.size()) {
      return Invalid("PNG length code is invalid");
    }
    const auto length_extra = Bits(kLengthExtra[length_index]);
    if (!length_extra.has_value()) {
      return Invalid("PNG deflate stream is truncated");
    }
    const std::size_t length = kLengthBase[length_index] + *length_extra;
    const auto distance_symbol = Decode(distances);
    if (!distance_symbol.has_value() ||
        *distance_symbol >= kDistanceBase.size()) {
      return Invalid("PNG distance code is invalid");
    }
    const auto distance_extra = Bits(kDistanceExtra[*distance_symbol]);
    if (!distance_extra.has_value()) {
      return Invalid("PNG deflate stream is truncated");
    }
    const std::size_t distance =
        kDistanceBase[*distance_symbol] + *distance_extra;
    if (distance > output_.size()) {
      return Invalid("PNG distance reaches before the start of the data");
    }
    if (output_limit_ - output_.size() < length) {
      return Invalid("PNG image data exceeds the expected size");
    }
    for (std::size_t copied = 0; copied < length; ++copied) {
      output_.push_back(output_[output_.size() - distance]);
    }
    return absl::OkStatus();
  }

  absl::Status Codes(const Huffman& literals, const Huffman& distances) {
    while (true) {
      const auto symbol = Decode(literals);
      if (!symbol.has_value()) {
        return Invalid("PNG literal code is invalid");
      }
      if (*symbol < 256) {
        if (output_.size() >= output_limit_) {
          return Invalid("PNG image data exceeds the expected size");
        }
        output_.push_back(static_cast<std::uint8_t>(*symbol));
      } else if (*symbol == 256) {
        return absl::OkStatus();
      } else {
        absl::Status status = Match(*symbol, distances);
        if (!status.ok()) {
          return status;
        }
      }
    }
  }

  std::span<const std::uint8_t> input_;
  std::size_t output_limit_;
  std::size_t position_ = 0;
  std::size_t bit_position_ = 0;
  std::vector<std::uint8_t> output_;
};

struct Header {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint8_t bit_depth = 0;
  std::uint8_t colour_type = 0;
  bool interlaced = false;
};

std::size_t Channels(std::uint8_t colour_type) {
  switch (colour_type) {
    case 2:
      return 3;
    case 4:
      return 2;
    case 6:
      return 4;
    default:
      return 1;
  }
}

bool ValidDepth(std::uint8_t colour_type, std::uint8_t depth) {
  switch (colour_type) {
    case 0:
      return depth == 1 || depth == 2 || depth == 4 || depth == 8 ||
             depth == 16;
    case 3:
      return depth == 1 || depth == 2 || depth == 4 || depth == 8;
    case 2:
    case 4:
    case 6:
      return depth == 8 || depth == 16;
    default:
      return false;
  }
}

struct Pass {
  std::uint32_t x_start;
  std::uint32_t y_start;
  std::uint32_t x_step;
  std::uint32_t y_step;
};

constexpr std::array<Pass, 7> kAdam7Storage{
    {{.x_start = 0, .y_start = 0, .x_step = 8, .y_step = 8},
     {.x_start = 4, .y_start = 0, .x_step = 8, .y_step = 8},
     {.x_start = 0, .y_start = 4, .x_step = 4, .y_step = 8},
     {.x_start = 2, .y_start = 0, .x_step = 4, .y_step = 4},
     {.x_start = 0, .y_start = 2, .x_step = 2, .y_step = 4},
     {.x_start = 1, .y_start = 0, .x_step = 2, .y_step = 2},
     {.x_start = 0, .y_start = 1, .x_step = 1, .y_step = 2}}};
constexpr std::span<const Pass> kAdam7(kAdam7Storage);
constexpr Pass kSinglePass{
    .x_start = 0, .y_start = 0, .x_step = 1, .y_step = 1};

std::vector<Pass> Passes(const Header& header) {
  if (header.interlaced) {
    return {kAdam7.begin(), kAdam7.end()};
  }
  return {kSinglePass};
}

std::uint32_t PassSize(std::uint32_t total, std::uint32_t start,
                       std::uint32_t step) {
  return total > start ? ((total - start) + step - 1) / step : 0;
}

std::size_t RowBytes(const Header& header, std::uint32_t width) {
  const std::size_t bits = static_cast<std::size_t>(width) *
                           Channels(header.colour_type) * header.bit_depth;
  return (bits + 7) / 8;
}

std::size_t RawSize(const Header& header) {
  std::size_t total = 0;
  for (const Pass& pass : Passes(header)) {
    const std::uint32_t width =
        PassSize(header.width, pass.x_start, pass.x_step);
    const std::uint32_t height =
        PassSize(header.height, pass.y_start, pass.y_step);
    if (width != 0 && height != 0) {
      total += (RowBytes(header, width) + 1) * height;
    }
  }
  return total;
}

std::uint8_t Paeth(int left, int up, int up_left) {
  const int estimate = (left + up) - up_left;
  const int left_distance = std::abs(estimate - left);
  const int up_distance = std::abs(estimate - up);
  const int up_left_distance = std::abs(estimate - up_left);
  if (left_distance <= up_distance && left_distance <= up_left_distance) {
    return static_cast<std::uint8_t>(left);
  }
  return static_cast<std::uint8_t>(up_distance <= up_left_distance ? up
                                                                   : up_left);
}

int Predict(std::uint8_t filter, int left, int up, int up_left) {
  switch (filter) {
    case 1:
      return left;
    case 2:
      return up;
    case 3:
      return (left + up) / 2;
    case 4:
      return Paeth(left, up, up_left);
    default:
      return 0;
  }
}

absl::StatusOr<std::vector<std::uint8_t>> Unfilter(
    std::span<const std::uint8_t> raw, std::size_t row_bytes,
    std::size_t pixel_bytes, std::uint32_t rows) {
  std::vector<std::uint8_t> out(row_bytes * rows, 0);
  for (std::size_t row = 0; row < rows; ++row) {
    const auto source = raw.subspan(row * (row_bytes + 1), row_bytes + 1);
    const std::uint8_t filter = source[0];
    if (filter > 4) {
      return Invalid("PNG scanline filter is invalid");
    }
    const std::size_t line = row * row_bytes;
    for (std::size_t index = 0; index < row_bytes; ++index) {
      const bool has_left = index >= pixel_bytes;
      const int left = has_left ? out[line + index - pixel_bytes] : 0;
      const int up = row > 0 ? out[line - row_bytes + index] : 0;
      const int up_left =
          row > 0 && has_left ? out[line - row_bytes + index - pixel_bytes] : 0;
      out[line + index] = static_cast<std::uint8_t>(
          source[index + 1] + Predict(filter, left, up, up_left));
    }
  }
  return out;
}

struct Palette {
  std::vector<std::array<std::uint8_t, 4>> entries;
};

struct ColourKey {
  bool present = false;
  std::vector<std::uint16_t> value;
};

std::uint32_t Sample(std::span<const std::uint8_t> line, const Header& header,
                     std::size_t index) {
  if (header.bit_depth == 16) {
    return (static_cast<std::uint32_t>(line[index * 2]) << 8) |
           line[(index * 2) + 1];
  }
  if (header.bit_depth == 8) {
    return line[index];
  }
  const std::size_t bit = index * header.bit_depth;
  const std::uint32_t shift = 8U - header.bit_depth - (bit % 8);
  return (static_cast<std::uint32_t>(line[bit / 8]) >> shift) &
         ((1U << header.bit_depth) - 1U);
}

std::uint8_t Scale(std::uint32_t value, std::uint8_t depth) {
  if (depth == 16) {
    return static_cast<std::uint8_t>(value >> 8);
  }
  const std::uint32_t maximum = (1U << depth) - 1U;
  return static_cast<std::uint8_t>((value * 255U) / maximum);
}

struct Decoded {
  Header header;
  Palette palette;
  ColourKey key;
};

bool Matches(const ColourKey& key, std::span<const std::uint32_t> samples) {
  return key.present &&
         std::equal(key.value.begin(), key.value.end(), samples.begin());
}

absl::Status ConvertPixel(std::span<const std::uint8_t> line,
                          const Decoded& source, std::size_t x,
                          std::span<std::uint8_t> rgba) {
  const Header& header = source.header;
  const std::size_t channels = Channels(header.colour_type);
  std::vector<std::uint32_t> samples(channels, 0);
  for (std::size_t channel = 0; channel < channels; ++channel) {
    samples[channel] = Sample(line, header, (x * channels) + channel);
  }
  if (header.colour_type == 3) {
    if (samples[0] >= source.palette.entries.size()) {
      return Invalid("PNG palette index is out of range");
    }
    const auto& entry = source.palette.entries[samples[0]];
    std::ranges::copy(entry, rgba.begin());
    return absl::OkStatus();
  }
  const bool has_colour = channels >= 3;
  const bool has_alpha = channels == 2 || channels == 4;
  const std::size_t colours = has_colour ? 3 : 1;
  for (std::size_t channel = 0; channel < 3; ++channel) {
    rgba[channel] = Scale(samples[has_colour ? channel : 0], header.bit_depth);
  }
  if (has_alpha) {
    rgba[3] = Scale(samples[colours], header.bit_depth);
  } else {
    const bool keyed = Matches(
        source.key, std::span<const std::uint32_t>(samples).first(colours));
    rgba[3] = keyed ? 0 : 255;
  }
  return absl::OkStatus();
}

struct Chunks {
  Decoded decoded;
  std::vector<std::uint8_t> compressed;
  bool has_header = false;
  bool has_palette = false;
  bool has_end = false;
  int data_state = 0;
};

absl::Status ReadHeader(std::span<const std::uint8_t> body,
                        const PngLimits& limits, Header* header) {
  if (body.size() != 13) {
    return Invalid("PNG header has the wrong size");
  }
  header->width = ReadBigEndian32(body);
  header->height = ReadBigEndian32(body.subspan(4));
  header->bit_depth = body[8];
  header->colour_type = body[9];
  if (header->width == 0 || header->height == 0 ||
      header->width > limits.max_width || header->height > limits.max_height ||
      static_cast<std::size_t>(header->width) * header->height >
          limits.max_pixels) {
    return Invalid("PNG dimensions are outside the limits");
  }
  if (!ValidDepth(header->colour_type, header->bit_depth)) {
    return Invalid("PNG bit depth and colour type are not allowed");
  }
  if (body[10] != 0 || body[11] != 0 || body[12] > 1) {
    return Invalid("PNG compression, filter or interlace method is unknown");
  }
  header->interlaced = body[12] == 1;
  return absl::OkStatus();
}

absl::Status ReadPalette(std::span<const std::uint8_t> body, Chunks* chunks) {
  const std::uint8_t colour_type = chunks->decoded.header.colour_type;
  if (chunks->data_state != 0 || chunks->has_palette || body.empty() ||
      body.size() % 3 != 0 || body.size() > 768 || colour_type == 0 ||
      colour_type == 4) {
    return Invalid("PNG palette is invalid");
  }
  chunks->has_palette = true;
  for (std::size_t index = 0; index < body.size(); index += 3) {
    chunks->decoded.palette.entries.push_back(
        {body[index], body[index + 1], body[index + 2], 255});
  }
  return absl::OkStatus();
}

absl::Status ReadTransparency(std::span<const std::uint8_t> body,
                              Chunks* chunks) {
  const Header& header = chunks->decoded.header;
  if (chunks->data_state != 0) {
    return Invalid("PNG transparency follows the image data");
  }
  if (header.colour_type == 3) {
    auto& entries = chunks->decoded.palette.entries;
    if (!chunks->has_palette || body.size() > entries.size()) {
      return Invalid("PNG transparency does not match the palette");
    }
    for (std::size_t index = 0; index < body.size(); ++index) {
      entries[index][3] = body[index];
    }
    return absl::OkStatus();
  }
  const std::size_t samples = header.colour_type == 0 ? 1 : 3;
  if ((header.colour_type != 0 && header.colour_type != 2) ||
      body.size() != samples * 2) {
    return Invalid("PNG transparency chunk is invalid");
  }
  chunks->decoded.key.present = true;
  chunks->decoded.key.value.clear();
  const std::uint32_t mask = (1U << header.bit_depth) - 1U;
  for (std::size_t index = 0; index < samples; ++index) {
    chunks->decoded.key.value.push_back(static_cast<std::uint16_t>(
        ((static_cast<std::uint32_t>(body[index * 2]) << 8) |
         body[(index * 2) + 1]) &
        mask));
  }
  return absl::OkStatus();
}

absl::Status ReadChunk(const std::string& type,
                       std::span<const std::uint8_t> body,
                       const PngLimits& limits, Chunks* chunks) {
  if (type == "IHDR") {
    if (chunks->has_header) {
      return Invalid("PNG has more than one header");
    }
    chunks->has_header = true;
    return ReadHeader(body, limits, &chunks->decoded.header);
  }
  if (!chunks->has_header) {
    return Invalid("PNG header is missing");
  }
  if (type == "PLTE") {
    return ReadPalette(body, chunks);
  }
  if (type == "tRNS") {
    return ReadTransparency(body, chunks);
  }
  if (type == "IDAT") {
    if (chunks->data_state == 2) {
      return Invalid("PNG image data is interrupted");
    }
    chunks->data_state = 1;
    if (body.size() >
        (limits.max_pixels * 8 + 65536) - chunks->compressed.size()) {
      return Invalid("PNG compressed data exceeds the limit");
    }
    chunks->compressed.insert(chunks->compressed.end(), body.begin(),
                              body.end());
    return absl::OkStatus();
  }
  if (type == "IEND") {
    chunks->has_end = true;
    return absl::OkStatus();
  }
  if (type.front() >= 'A' && type.front() <= 'Z') {
    return Invalid("PNG has an unknown critical chunk");
  }
  return absl::OkStatus();
}

bool IsChunkType(const std::string& type) {
  return std::ranges::all_of(type, [](char character) {
    return (character >= 'A' && character <= 'Z') ||
           (character >= 'a' && character <= 'z');
  });
}

absl::Status ReadChunks(std::span<const std::uint8_t> data,
                        const PngLimits& limits, Chunks* chunks) {
  std::size_t position = kSignature.size();
  while (!chunks->has_end) {
    if (data.size() - position < 12) {
      return Invalid("PNG is truncated");
    }
    const std::uint32_t length = ReadBigEndian32(data.subspan(position));
    if (length > 0x7FFFFFFFU || data.size() - position - 12 < length) {
      return Invalid("PNG chunk is truncated");
    }
    const auto checked =
        data.subspan(position + 4, 4 + static_cast<std::size_t>(length));
    const std::string type(checked.begin(), checked.begin() + 4);
    if (!IsChunkType(type)) {
      return Invalid("PNG chunk type is invalid");
    }
    const std::uint32_t crc =
        ReadBigEndian32(data.subspan(position + 8 + length));
    if (Crc32(checked) != crc) {
      return Invalid("PNG chunk checksum does not match");
    }
    if (type != "IDAT" && chunks->data_state == 1) {
      chunks->data_state = 2;
    }
    absl::Status status = ReadChunk(type, checked.subspan(4), limits, chunks);
    if (!status.ok()) {
      return status;
    }
    position += 12 + static_cast<std::size_t>(length);
  }
  return absl::OkStatus();
}

absl::StatusOr<std::vector<std::uint8_t>> Inflate(
    const std::vector<std::uint8_t>& zlib, std::size_t expected) {
  if (zlib.size() < 6 || (zlib[0] & 0x0F) != 8 || (zlib[0] >> 4) > 7 ||
      ((static_cast<unsigned>(zlib[0]) << 8) | zlib[1]) % 31 != 0 ||
      (zlib[1] & 0x20) != 0) {
    return Invalid("PNG zlib header is invalid");
  }
  const std::span<const std::uint8_t> view(zlib);
  Inflater inflater(view.subspan(2), expected);
  auto raw = inflater.Run();
  if (!raw.ok()) {
    return raw.status();
  }
  const std::size_t trailer = 2 + inflater.Consumed();
  if (view.size() < trailer + 4 ||
      ReadBigEndian32(view.subspan(trailer)) != Adler32(*raw)) {
    return Invalid("PNG zlib checksum does not match");
  }
  if (raw->size() != expected) {
    return Invalid("PNG image data is shorter than expected");
  }
  return raw;
}

absl::Status Compose(const Decoded& source, std::span<const std::uint8_t> raw,
                     PngImage* image) {
  const Header& header = source.header;
  const std::size_t pixel_bytes = std::max<std::size_t>(
      1, (Channels(header.colour_type) * header.bit_depth) / 8);
  std::size_t offset = 0;
  for (const Pass& pass : Passes(header)) {
    const std::uint32_t width =
        PassSize(header.width, pass.x_start, pass.x_step);
    const std::uint32_t height =
        PassSize(header.height, pass.y_start, pass.y_step);
    if (width == 0 || height == 0) {
      continue;
    }
    const std::size_t row_bytes = RowBytes(header, width);
    const std::size_t size = (row_bytes + 1) * height;
    auto lines =
        Unfilter(raw.subspan(offset, size), row_bytes, pixel_bytes, height);
    if (!lines.ok()) {
      return lines.status();
    }
    offset += size;
    const std::span<const std::uint8_t> lines_view(*lines);
    for (std::uint32_t row = 0; row < height; ++row) {
      const auto line = lines_view.subspan(
          static_cast<std::size_t>(row) * row_bytes, row_bytes);
      const std::size_t y =
          pass.y_start + (static_cast<std::size_t>(row) * pass.y_step);
      for (std::uint32_t column = 0; column < width; ++column) {
        const std::size_t x =
            pass.x_start + (static_cast<std::size_t>(column) * pass.x_step);
        const std::span<std::uint8_t> pixel =
            std::span(image->rgba).subspan(((y * header.width) + x) * 4, 4);
        absl::Status status = ConvertPixel(line, source, column, pixel);
        if (!status.ok()) {
          return status;
        }
      }
    }
  }
  return absl::OkStatus();
}

}

absl::StatusOr<PngImage> DecodePng(std::span<const std::uint8_t> data,
                                   const PngLimits& limits) {
  if (data.size() < kSignature.size() ||
      !std::ranges::equal(data.first(kSignature.size()), kSignature)) {
    return Invalid("PNG signature is missing");
  }
  Chunks chunks;
  absl::Status status = ReadChunks(data, limits, &chunks);
  if (!status.ok()) {
    return status;
  }
  const Header& header = chunks.decoded.header;
  if (chunks.compressed.empty()) {
    return Invalid("PNG has no image data");
  }
  if (header.colour_type == 3 && !chunks.has_palette) {
    return Invalid("PNG palette is missing");
  }
  auto raw = Inflate(chunks.compressed, RawSize(header));
  if (!raw.ok()) {
    return raw.status();
  }
  PngImage image;
  image.width = header.width;
  image.height = header.height;
  image.rgba.assign(static_cast<std::size_t>(header.width) * header.height * 4,
                    0);
  status = Compose(chunks.decoded, *raw, &image);
  if (!status.ok()) {
    return status;
  }
  return image;
}

}
