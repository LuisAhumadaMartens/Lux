#include "penumbra/apple/core_media_convert.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"

namespace penumbra::apple {
namespace {

struct CodecRecord {
  FourCharCode codec_type = 0;
  const char* atom = nullptr;
};

absl::StatusOr<CodecRecord> RecordFor(CodecId codec) {
  switch (codec) {
    case CodecId::kH264:
      return CodecRecord{.codec_type = kCMVideoCodecType_H264, .atom = "avcC"};
    case CodecId::kHevc:
      return CodecRecord{.codec_type = kCMVideoCodecType_HEVC, .atom = "hvcC"};
    case CodecId::kAv1:
      return CodecRecord{.codec_type = kCMVideoCodecType_AV1, .atom = "av1C"};
    default:
      return absl::UnimplementedError(
          absl::StrCat("The sample-buffer path has no format description for ", CodecName(codec)));
  }
}

absl::Status ValidateRecord(CodecId codec, std::span<const uint8_t> record) {
  switch (codec) {
    case CodecId::kH264:
      if (record.size() < 7 || record[0] != 1) {
        return absl::InvalidArgumentError("Malformed avcC record");
      }
      return absl::OkStatus();
    case CodecId::kHevc:
      if (record.size() < 23 || record[0] != 1) {
        return absl::InvalidArgumentError("Malformed hvcC record");
      }
      return absl::OkStatus();
    case CodecId::kAv1:
      if (record.size() < 4 || record[0] != 0x81) {
        return absl::InvalidArgumentError("Malformed av1C record");
      }
      return absl::OkStatus();
    default:
      return absl::UnimplementedError("Unsupported codec record");
  }
}

size_t NalLengthSizeOf(CodecId codec, std::span<const uint8_t> record) {
  const size_t index = codec == CodecId::kH264 ? 4 : 21;
  return size_t{static_cast<uint8_t>(record[index] & 0x03)} + 1;
}

CFStringRef PrimariesName(uint8_t code) {
  switch (code) {
    case 1:
      return kCMFormatDescriptionColorPrimaries_ITU_R_709_2;
    case 5:
      return kCMFormatDescriptionColorPrimaries_EBU_3213;
    case 6:
      return kCMFormatDescriptionColorPrimaries_SMPTE_C;
    case 9:
      return kCMFormatDescriptionColorPrimaries_ITU_R_2020;
    case 11:
      return kCMFormatDescriptionColorPrimaries_DCI_P3;
    case 12:
      return kCMFormatDescriptionColorPrimaries_P3_D65;
    default:
      return nullptr;
  }
}

CFStringRef TransferName(uint8_t code) {
  switch (code) {
    case 1:
    case 6:
      return kCMFormatDescriptionTransferFunction_ITU_R_709_2;
    case 7:
      return kCMFormatDescriptionTransferFunction_SMPTE_240M_1995;
    case 8:
      return kCMFormatDescriptionTransferFunction_Linear;
    case 13:
      return kCMFormatDescriptionTransferFunction_sRGB;
    case 14:
    case 15:
      return kCMFormatDescriptionTransferFunction_ITU_R_2020;
    case 16:
      return kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ;
    case 17:
      return kCMFormatDescriptionTransferFunction_SMPTE_ST_428_1;
    case 18:
      return kCMFormatDescriptionTransferFunction_ITU_R_2100_HLG;
    default:
      return nullptr;
  }
}

CFStringRef MatrixName(uint8_t code) {
  switch (code) {
    case 1:
      return kCMFormatDescriptionYCbCrMatrix_ITU_R_709_2;
    case 5:
    case 6:
      return kCMFormatDescriptionYCbCrMatrix_ITU_R_601_4;
    case 7:
      return kCMFormatDescriptionYCbCrMatrix_SMPTE_240M_1995;
    case 9:
      return kCMFormatDescriptionYCbCrMatrix_ITU_R_2020;
    default:
      return nullptr;
  }
}

CoreFoundationOwned<CFMutableDictionaryRef> MakeDictionary() {
  return CoreFoundationOwned<CFMutableDictionaryRef>(CFDictionaryCreateMutable(
      kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
}

CoreFoundationOwned<CFStringRef> MakeString(const char* text) {
  return CoreFoundationOwned<CFStringRef>(
      CFStringCreateWithCString(kCFAllocatorDefault, text, kCFStringEncodingASCII));
}

CoreFoundationOwned<CFNumberRef> MakeNumber(int64_t value) {
  return CoreFoundationOwned<CFNumberRef>(
      CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt64Type, &value));
}

CoreFoundationOwned<CFDataRef> MakeData(std::span<const uint8_t> bytes) {
  return CoreFoundationOwned<CFDataRef>(
      CFDataCreate(kCFAllocatorDefault, bytes.data(), static_cast<CFIndex>(bytes.size())));
}

void SetColour(CFMutableDictionaryRef extensions, const ColorSpace& colour) {
  if (CFStringRef name = PrimariesName(colour.primaries)) {
    CFDictionarySetValue(extensions, kCMFormatDescriptionExtension_ColorPrimaries, name);
  }
  if (CFStringRef name = TransferName(colour.transfer)) {
    CFDictionarySetValue(extensions, kCMFormatDescriptionExtension_TransferFunction, name);
  }
  if (CFStringRef name = MatrixName(colour.matrix)) {
    CFDictionarySetValue(extensions, kCMFormatDescriptionExtension_YCbCrMatrix, name);
  }
  if (colour.range_specified) {
    CFDictionarySetValue(extensions, kCMFormatDescriptionExtension_FullRangeVideo,
                         colour.full_range ? kCFBooleanTrue : kCFBooleanFalse);
  }
}

void SetPixelAspectRatio(CFMutableDictionaryRef extensions, Rational ratio) {
  if (!ratio.is_positive() || ratio == Rational::Of(1, 1)) {
    return;
  }
  const auto horizontal = MakeNumber(ratio.numerator());
  const auto vertical = MakeNumber(ratio.denominator());
  auto aspect = MakeDictionary();
  CFDictionarySetValue(aspect.get(), kCMFormatDescriptionKey_PixelAspectRatioHorizontalSpacing,
                       horizontal.get());
  CFDictionarySetValue(aspect.get(), kCMFormatDescriptionKey_PixelAspectRatioVerticalSpacing,
                       vertical.get());
  CFDictionarySetValue(extensions, kCMFormatDescriptionExtension_PixelAspectRatio, aspect.get());
}

constexpr Boolean kCreateAttachments = 1;

absl::Status StatusFromOs(std::string_view call, OSStatus status) {
  return absl::InternalError(
      absl::StrCat(call, " failed with OSStatus ", static_cast<int>(status)));
}

std::optional<std::vector<uint8_t>> ConvertAnnexB(std::span<const uint8_t> data,
                                                  size_t length_size) {
  const size_t size = data.size();
  const auto start_code_at = [&](size_t index) {
    return index + 3 <= size && data[index] == 0 && data[index + 1] == 0 && data[index + 2] == 1;
  };
  size_t cursor = 0;
  while (cursor < size && !start_code_at(cursor)) {
    ++cursor;
  }
  if (cursor >= size) {
    return std::nullopt;
  }
  const uint64_t limit = length_size >= 4 ? std::numeric_limits<uint32_t>::max()
                                          : (uint64_t{1} << (8 * length_size)) - 1;
  std::vector<uint8_t> result;
  result.reserve(size + 16);
  size_t begin = cursor + 3;
  while (begin <= size) {
    size_t next = begin;
    while (next < size && !start_code_at(next)) {
      ++next;
    }
    size_t end = next;
    while (end > begin && data[end - 1] == 0) {
      --end;
    }
    const size_t length = end - begin;
    if (length > limit) {
      return std::nullopt;
    }
    if (length > 0) {
      for (size_t shift = length_size; shift > 0; --shift) {
        result.push_back(static_cast<uint8_t>(length >> (8 * (shift - 1)) & 0xFF));
      }
      result.insert(result.end(), data.begin() + static_cast<ptrdiff_t>(begin),
                    data.begin() + static_cast<ptrdiff_t>(end));
    }
    if (next >= size) {
      break;
    }
    begin = next + 3;
  }
  if (result.empty()) {
    return std::nullopt;
  }
  return result;
}

void ReleaseSharedBytes(void* reference, [[maybe_unused]] void* block,
                        [[maybe_unused]] size_t size) {
  const std::unique_ptr<SharedBytes> owner(static_cast<SharedBytes*>(reference));
}

template <typename To, typename From>
To DropConst(From pointer) {
  return std::bit_cast<To>(std::bit_cast<uintptr_t>(pointer));
}

absl::StatusOr<CoreFoundationOwned<CMBlockBufferRef>> WrapBytes(const SharedBytes& bytes) {
  auto owner = std::make_unique<SharedBytes>(bytes);
  const size_t size = owner->size();
  const CMBlockBufferCustomBlockSource source = {
      .version = kCMBlockBufferCustomBlockSourceVersion,
      .AllocateBlock = nullptr,
      .FreeBlock = ReleaseSharedBytes,
      .refCon = owner.get(),
  };
  CMBlockBufferRef block = nullptr;
  const OSStatus status =
      CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, DropConst<void*>(owner->data()), size,
                                         kCFAllocatorNull, &source, 0, size, 0, &block);
  if (status != noErr) {
    return StatusFromOs("CMBlockBufferCreateWithMemoryBlock", status);
  }
  [[maybe_unused]] const SharedBytes* released = owner.release();
  return CoreFoundationOwned<CMBlockBufferRef>(block);
}

}

CMTime ToCoreMediaTime(MediaTime time) {
  if (time.is_unknown()) {
    return kCMTimeInvalid;
  }
  if (time.is_infinite()) {
    return time > MediaTime::Zero() ? kCMTimePositiveInfinity : kCMTimeNegativeInfinity;
  }
  return CMTimeMake(time.InMicroseconds(), kCoreMediaMicrosecondTimescale);
}

MediaTime FromCoreMediaTime(CMTime time) {
  if (!CMTIME_IS_VALID(time) || CMTIME_IS_INDEFINITE(time)) {
    return MediaTime::Unknown();
  }
  if (CMTIME_IS_POSITIVE_INFINITY(time)) {
    return MediaTime::Infinite();
  }
  if (CMTIME_IS_NEGATIVE_INFINITY(time)) {
    return MediaTime::NegativeInfinite();
  }
  const CMTime micros = CMTimeConvertScale(time, kCoreMediaMicrosecondTimescale,
                                           kCMTimeRoundingMethod_RoundHalfAwayFromZero);
  if ((micros.flags & kCMTimeFlags_Valid) == 0) {
    return MediaTime::Unknown();
  }
  if ((micros.flags & kCMTimeFlags_PositiveInfinity) != 0) {
    return MediaTime::Infinite();
  }
  if ((micros.flags & kCMTimeFlags_NegativeInfinity) != 0) {
    return MediaTime::NegativeInfinite();
  }
  return MediaTime::FromMicroseconds(micros.value);
}

CMTime ToCoreMediaTime(Timestamp timestamp) {
  if (!timestamp.is_known() || !timestamp.time_base.is_positive()) {
    return kCMTimeInvalid;
  }
  const int64_t denominator = timestamp.time_base.denominator();
  int64_t value = 0;
  if (denominator <= std::numeric_limits<int32_t>::max() &&
      !__builtin_mul_overflow(timestamp.value, timestamp.time_base.numerator(), &value)) {
    return CMTimeMake(value, static_cast<int32_t>(denominator));
  }
  const std::optional<MediaTime> time = ToMediaTime(timestamp, Rounding::kNearest);
  return time.has_value() ? ToCoreMediaTime(*time) : kCMTimeInvalid;
}

absl::StatusOr<VideoFormatDescription> CreateVideoFormatDescription(const StreamInfo& info) {
  const absl::StatusOr<CodecRecord> record = RecordFor(info.codec);
  if (!record.ok()) {
    return record.status();
  }
  const auto* video = std::get_if<VideoInfo>(&info.format);
  if (video == nullptr) {
    return absl::InvalidArgumentError("The stream is not a video stream");
  }
  if (video->coded_width <= 0 || video->coded_height <= 0) {
    return absl::InvalidArgumentError("The video stream has no coded size");
  }
  if (absl::Status valid = ValidateRecord(info.codec, info.codec_config.span()); !valid.ok()) {
    return valid;
  }
  const auto data = MakeData(info.codec_config.span());
  const auto atom_name = MakeString(record->atom);
  auto atoms = MakeDictionary();
  CFDictionarySetValue(atoms.get(), atom_name.get(), data.get());
  auto extensions = MakeDictionary();
  CFDictionarySetValue(extensions.get(),
                       kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, atoms.get());
  SetColour(extensions.get(), video->color);
  SetPixelAspectRatio(extensions.get(), video->sample_aspect_ratio);
  CMVideoFormatDescriptionRef format = nullptr;
  const OSStatus status =
      CMVideoFormatDescriptionCreate(kCFAllocatorDefault, record->codec_type, video->coded_width,
                                     video->coded_height, extensions.get(), &format);
  if (status != noErr) {
    return StatusFromOs("CMVideoFormatDescriptionCreate", status);
  }
  return VideoFormatDescription(format);
}

absl::StatusOr<SampleBuffer> CreateVideoSampleBuffer(const EncodedSample& sample,
                                                     const StreamInfo& info,
                                                     CMVideoFormatDescriptionRef format) {
  if (format == nullptr) {
    return absl::InvalidArgumentError("A format description is required");
  }
  if (sample.encryption.has_value()) {
    return absl::UnimplementedError("Encrypted samples are not enqueued before FairPlay support");
  }
  if (sample.data.empty()) {
    return absl::InvalidArgumentError("The sample has no data");
  }
  if (!sample.pts.is_known()) {
    return absl::InvalidArgumentError("The sample has no presentation time");
  }
  const absl::StatusOr<CodecRecord> record = RecordFor(info.codec);
  if (!record.ok()) {
    return record.status();
  }
  SharedBytes payload = sample.data;
  if (info.codec != CodecId::kAv1 && info.nal_unit_framing == NalUnitFraming::kAnnexB) {
    if (absl::Status valid = ValidateRecord(info.codec, info.codec_config.span()); !valid.ok()) {
      return valid;
    }
    std::optional<std::vector<uint8_t>> converted =
        ConvertAnnexB(sample.data.span(), NalLengthSizeOf(info.codec, info.codec_config.span()));
    if (!converted.has_value()) {
      return absl::InvalidArgumentError("The Annex B sample is malformed");
    }
    payload = SharedBytes::Adopt(std::move(*converted));
  }
  absl::StatusOr<CoreFoundationOwned<CMBlockBufferRef>> block = WrapBytes(payload);
  if (!block.ok()) {
    return block.status();
  }
  const CMSampleTimingInfo timing = {
      .duration = ToCoreMediaTime(sample.duration),
      .presentationTimeStamp = ToCoreMediaTime(sample.pts),
      .decodeTimeStamp = ToCoreMediaTime(sample.dts),
  };
  const size_t size = payload.size();
  CMSampleBufferRef buffer = nullptr;
  const OSStatus status = CMSampleBufferCreateReady(kCFAllocatorDefault, block->get(), format, 1, 1,
                                                    &timing, 1, &size, &buffer);
  if (status != noErr) {
    return StatusFromOs("CMSampleBufferCreateReady", status);
  }
  SampleBuffer result(buffer);
  if (!sample.key_frame) {
    CFArrayRef attachments =
        CMSampleBufferGetSampleAttachmentsArray(result.get(), kCreateAttachments);
    if (attachments != nullptr && CFArrayGetCount(attachments) > 0) {
      auto* entry = DropConst<CFMutableDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0));
      CFDictionarySetValue(entry, kCMSampleAttachmentKey_NotSync, kCFBooleanTrue);
    }
  }
  return result;
}

}
