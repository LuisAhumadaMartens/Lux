#include "penumbra/apple/core_media_convert.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
#include "umbra/codec/alac.h"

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

struct AudioRecord {
  AudioFormatID format_id = 0;
  UInt32 frames_per_packet = 0;
};

absl::StatusOr<AudioRecord> AudioRecordFor(CodecId codec) {
  switch (codec) {
    case CodecId::kAac:
      return AudioRecord{.format_id = kAudioFormatMPEG4AAC, .frames_per_packet = 1024};
    case CodecId::kMp3:
      return AudioRecord{.format_id = kAudioFormatMPEGLayer3, .frames_per_packet = 1152};
    case CodecId::kAc3:
      return AudioRecord{.format_id = kAudioFormatAC3, .frames_per_packet = 1536};
    case CodecId::kEac3:
      return AudioRecord{.format_id = kAudioFormatEnhancedAC3, .frames_per_packet = 1536};
    case CodecId::kPcm:
      return AudioRecord{.format_id = kAudioFormatLinearPCM, .frames_per_packet = 1};
    case CodecId::kAlac:
      return AudioRecord{.format_id = kAudioFormatAppleLossless, .frames_per_packet = 0};
    default:
      return absl::UnimplementedError(absl::StrCat(
          "The sample-buffer audio path has no format description for ", CodecName(codec)));
  }
}

constexpr int32_t kLowestMpeg1SampleRate = 32000;

UInt32 FramesPerPacket(const AudioRecord& record, int32_t sample_rate) {
  const bool halved =
      record.format_id == kAudioFormatMPEGLayer3 && sample_rate < kLowestMpeg1SampleRate;
  return halved ? record.frames_per_packet / 2 : record.frames_per_packet;
}

AudioChannelLayoutTag ChannelLayoutTagFor(int32_t channels) {
  switch (channels) {
    case 1:
      return kAudioChannelLayoutTag_Mono;
    case 2:
      return kAudioChannelLayoutTag_Stereo;
    case 3:
      return kAudioChannelLayoutTag_MPEG_3_0_A;
    case 4:
      return kAudioChannelLayoutTag_Quadraphonic;
    case 5:
      return kAudioChannelLayoutTag_MPEG_5_0_A;
    case 6:
      return kAudioChannelLayoutTag_MPEG_5_1_A;
    case 7:
      return kAudioChannelLayoutTag_MPEG_6_1_A;
    case 8:
      return kAudioChannelLayoutTag_MPEG_7_1_A;
    default:
      return kAudioChannelLayoutTag_DiscreteInOrder | static_cast<UInt32>(channels);
  }
}

absl::Status ConfigurePcm(SampleFormat format, AudioStreamBasicDescription& description) {
  description.mFormatFlags = kAudioFormatFlagIsPacked;
  switch (format) {
    case SampleFormat::kU8:
      description.mBitsPerChannel = 8;
      break;
    case SampleFormat::kS16:
      description.mBitsPerChannel = 16;
      description.mFormatFlags |= kAudioFormatFlagIsSignedInteger;
      break;
    case SampleFormat::kS32:
      description.mBitsPerChannel = 32;
      description.mFormatFlags |= kAudioFormatFlagIsSignedInteger;
      break;
    case SampleFormat::kF32:
      description.mBitsPerChannel = 32;
      description.mFormatFlags |= kAudioFormatFlagIsFloat;
      break;
    default:
      return absl::UnimplementedError("The PCM sample format is not interleaved PCM");
  }
  description.mBytesPerFrame = (description.mBitsPerChannel / 8) * description.mChannelsPerFrame;
  description.mBytesPerPacket = description.mBytesPerFrame;
  return absl::OkStatus();
}

constexpr std::array<AudioChannelLayoutTag, 8> kAlacChannelLayouts{
    kAudioChannelLayoutTag_Mono,    kAudioChannelLayoutTag_Stereo,  kAudioChannelLayoutTag_AAC_3_0,
    kAudioChannelLayoutTag_AAC_4_0, kAudioChannelLayoutTag_AAC_5_0, kAudioChannelLayoutTag_AAC_5_1,
    kAudioChannelLayoutTag_AAC_6_1, kAudioChannelLayoutTag_AAC_7_1,
};

AudioFormatFlags AlacSourceFlags(uint8_t bit_depth) {
  switch (bit_depth) {
    case 16:
      return kAppleLosslessFormatFlag_16BitSourceData;
    case 20:
      return kAppleLosslessFormatFlag_20BitSourceData;
    case 24:
      return kAppleLosslessFormatFlag_24BitSourceData;
    case 32:
      return kAppleLosslessFormatFlag_32BitSourceData;
    default:
      return 0;
  }
}

CMTime ShortAlacPacketDuration(Timestamp duration, const StreamInfo& info,
                               UInt32 frames_per_packet) {
  const auto* audio = std::get_if<AudioInfo>(&info.format);
  if (audio == nullptr || audio->sample_rate <= 0) {
    return kCMTimeInvalid;
  }
  const CMTime frames = CMTimeConvertScale(ToCoreMediaTime(duration), audio->sample_rate,
                                           kCMTimeRoundingMethod_RoundHalfAwayFromZero);
  return CMTIME_IS_NUMERIC(frames) && frames.value > 0 &&
                 std::cmp_less(frames.value, frames_per_packet)
             ? frames
             : kCMTimeInvalid;
}

void AppendDescriptor(std::vector<uint8_t>& out, uint8_t tag, const std::vector<uint8_t>& body) {
  out.push_back(tag);
  out.push_back(static_cast<uint8_t>(body.size()));
  out.insert(out.end(), body.begin(), body.end());
}

constexpr size_t kMaxAudioSpecificConfigSize = 64;

std::vector<uint8_t> EsDescriptorFor(std::span<const uint8_t> config) {
  std::vector<uint8_t> specific;
  AppendDescriptor(specific, 0x05, std::vector<uint8_t>(config.begin(), config.end()));
  std::vector<uint8_t> decoder = {0x40, 0x15, 0x00, 0x00, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  decoder.insert(decoder.end(), specific.begin(), specific.end());
  std::vector<uint8_t> es = {0x00, 0x00, 0x00};
  AppendDescriptor(es, 0x04, decoder);
  AppendDescriptor(es, 0x06, {0x02});
  std::vector<uint8_t> out;
  AppendDescriptor(out, 0x03, es);
  return out;
}

absl::StatusOr<std::span<const uint8_t>> StripAdts(std::span<const uint8_t> frame) {
  if (frame.size() < 7 || frame[0] != 0xFF || (frame[1] & 0xF6) != 0xF0) {
    return absl::InvalidArgumentError("Malformed ADTS header");
  }
  const bool has_crc = (frame[1] & 0x01) == 0;
  const size_t header = has_crc ? 9 : 7;
  const size_t length = (size_t{static_cast<uint8_t>(frame[3] & 0x03)} << 11) |
                        (size_t{frame[4]} << 3) | (size_t{frame[5]} >> 5);
  if (length != frame.size() || length <= header) {
    return absl::InvalidArgumentError("The ADTS frame length does not match the sample");
  }
  return frame.subspan(header);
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

absl::StatusOr<SampleBuffer> CreateTimedAudioPacket(CMBlockBufferRef block,
                                                    CMAudioFormatDescriptionRef format, size_t size,
                                                    CMTime pts, CMTime duration) {
  const CMSampleTimingInfo timing = {
      .duration = duration, .presentationTimeStamp = pts, .decodeTimeStamp = kCMTimeInvalid};
  CMSampleBufferRef buffer = nullptr;
  const OSStatus status = CMSampleBufferCreateReady(kCFAllocatorDefault, block, format, 1, 1,
                                                    &timing, 1, &size, &buffer);
  if (status != noErr) {
    return StatusFromOs("CMSampleBufferCreateReady", status);
  }
  return SampleBuffer(buffer);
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

namespace {

constexpr int32_t kMaxDecodedDimension = 16384;

struct DecodedLayout {
  OSType format = 0;
  size_t sample_bytes = 1;
  bool planar_chroma = false;
  int shift = 0;
};

std::optional<DecodedLayout> LayoutOf(const DecodedVideoFrame& frame) {
  const bool full = frame.color.range_specified && frame.color.full_range;
  const OSType eight = full ? kCVPixelFormatType_420YpCbCr8BiPlanarFullRange
                            : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
  const OSType ten = full ? kCVPixelFormatType_420YpCbCr10BiPlanarFullRange
                          : kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange;
  switch (frame.format) {
    case PixelFormat::kI420:
      return DecodedLayout{.format = eight, .sample_bytes = 1, .planar_chroma = true, .shift = 0};
    case PixelFormat::kNv12:
      return DecodedLayout{.format = eight, .sample_bytes = 1, .planar_chroma = false, .shift = 0};
    case PixelFormat::kI010:
      return DecodedLayout{.format = ten, .sample_bytes = 2, .planar_chroma = true, .shift = 6};
    case PixelFormat::kP010:
      return DecodedLayout{.format = ten, .sample_bytes = 2, .planar_chroma = false, .shift = 0};
    case PixelFormat::kUnknown:
    case PixelFormat::kOpaque:
      return std::nullopt;
  }
  return std::nullopt;
}

struct PlaneBytes {
  std::span<const uint8_t> bytes;
  size_t stride = 0;

  [[nodiscard]] std::span<const uint8_t> Row(size_t row, size_t length) const {
    return bytes.subspan(row * stride, length);
  }
};

std::optional<PlaneBytes> ViewOf(const VideoPlane& plane, size_t rows, size_t row_bytes) {
  if (plane.data == nullptr || plane.stride <= 0 || rows == 0 ||
      static_cast<size_t>(plane.stride) < row_bytes) {
    return std::nullopt;
  }
  const auto stride = static_cast<size_t>(plane.stride);
  return PlaneBytes{
      .bytes = std::span<const uint8_t>(plane.data, (stride * (rows - 1)) + row_bytes),
      .stride = stride};
}

struct PlaneTarget {
  std::span<uint8_t> bytes;
  size_t stride = 0;

  [[nodiscard]] std::span<uint8_t> Row(size_t row, size_t length) const {
    return bytes.subspan(row * stride, length);
  }
};

std::optional<PlaneTarget> TargetOf(CVPixelBufferRef buffer, size_t plane, size_t rows,
                                    size_t row_bytes) {
  auto* base = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(buffer, plane));
  const size_t stride = CVPixelBufferGetBytesPerRowOfPlane(buffer, plane);
  if (base == nullptr || stride < row_bytes ||
      CVPixelBufferGetHeightOfPlane(buffer, plane) < rows) {
    return std::nullopt;
  }
  return PlaneTarget{.bytes = std::span<uint8_t>(base, stride * rows), .stride = stride};
}

void LoadSamples(std::span<const uint8_t> bytes, std::span<uint16_t> samples) {
  std::memcpy(samples.data(), bytes.data(), samples.size_bytes());
}

void StoreSamples(std::span<const uint16_t> samples, std::span<uint8_t> bytes) {
  std::memcpy(bytes.data(), samples.data(), samples.size_bytes());
}

void CopyPlane(const PlaneBytes& source, const PlaneTarget& target, size_t rows, size_t samples,
               const DecodedLayout& layout, std::vector<uint16_t>& scratch) {
  const size_t row_bytes = samples * layout.sample_bytes;
  for (size_t row = 0; row < rows; ++row) {
    const std::span<const uint8_t> from = source.Row(row, row_bytes);
    const std::span<uint8_t> into = target.Row(row, row_bytes);
    if (layout.shift == 0) {
      std::ranges::copy(from, into.begin());
      continue;
    }
    scratch.resize(samples);
    LoadSamples(from, scratch);
    for (uint16_t& sample : scratch) {
      sample = static_cast<uint16_t>(sample << layout.shift);
    }
    StoreSamples(scratch, into);
  }
}

void InterleaveChroma(const PlaneBytes& first, const PlaneBytes& second, const PlaneTarget& target,
                      size_t rows, size_t samples, const DecodedLayout& layout,
                      std::vector<uint16_t>& scratch) {
  const size_t row_bytes = samples * layout.sample_bytes;
  for (size_t row = 0; row < rows; ++row) {
    const std::span<const uint8_t> blue = first.Row(row, row_bytes);
    const std::span<const uint8_t> red = second.Row(row, row_bytes);
    const std::span<uint8_t> into = target.Row(row, row_bytes * 2);
    if (layout.sample_bytes == 1) {
      for (size_t index = 0; index < samples; ++index) {
        into[index * 2] = blue[index];
        into[(index * 2) + 1] = red[index];
      }
      continue;
    }
    scratch.resize(samples * 4);
    const std::span<uint16_t> all(scratch);
    const std::span<uint16_t> blue_samples = all.subspan(0, samples);
    const std::span<uint16_t> red_samples = all.subspan(samples, samples);
    const std::span<uint16_t> mixed = all.subspan(samples * 2, samples * 2);
    LoadSamples(blue, blue_samples);
    LoadSamples(red, red_samples);
    for (size_t index = 0; index < samples; ++index) {
      mixed[index * 2] = static_cast<uint16_t>(blue_samples[index] << layout.shift);
      mixed[(index * 2) + 1] = static_cast<uint16_t>(red_samples[index] << layout.shift);
    }
    StoreSamples(mixed, into);
  }
}

absl::Status CopyPixels(const DecodedVideoFrame& frame, const DecodedLayout& layout,
                        CVPixelBufferRef buffer) {
  const auto width = static_cast<size_t>(frame.width);
  const auto height = static_cast<size_t>(frame.height);
  const size_t chroma_width = (width + 1) / 2;
  const size_t chroma_height = (height + 1) / 2;
  const size_t luma_bytes = width * layout.sample_bytes;
  const size_t chroma_bytes = chroma_width * layout.sample_bytes;
  const std::optional<PlaneBytes> luma = ViewOf(frame.planes[0], height, luma_bytes);
  const std::optional<PlaneBytes> first = ViewOf(
      frame.planes[1], chroma_height, layout.planar_chroma ? chroma_bytes : chroma_bytes * 2);
  const std::optional<PlaneBytes> second =
      layout.planar_chroma ? ViewOf(frame.planes[2], chroma_height, chroma_bytes) : first;
  if (!luma.has_value() || !first.has_value() || !second.has_value()) {
    return absl::InvalidArgumentError("The decoded frame has a missing or short plane");
  }
  const std::optional<PlaneTarget> luma_target = TargetOf(buffer, 0, height, luma_bytes);
  const std::optional<PlaneTarget> chroma_target =
      TargetOf(buffer, 1, chroma_height, chroma_bytes * 2);
  if (!luma_target.has_value() || !chroma_target.has_value()) {
    return absl::InternalError("The pixel buffer does not match the decoded frame");
  }
  std::vector<uint16_t> scratch;
  CopyPlane(*luma, *luma_target, height, width, layout, scratch);
  if (layout.planar_chroma) {
    InterleaveChroma(*first, *second, *chroma_target, chroma_height, chroma_width, layout, scratch);
  } else {
    CopyPlane(*first, *chroma_target, chroma_height, chroma_width * 2, layout, scratch);
  }
  return absl::OkStatus();
}

void AttachColour(CVPixelBufferRef buffer, const ColorSpace& colour) {
  if (CFStringRef name = PrimariesName(colour.primaries)) {
    CVBufferSetAttachment(buffer, kCVImageBufferColorPrimariesKey, name,
                          kCVAttachmentMode_ShouldPropagate);
  }
  if (CFStringRef name = TransferName(colour.transfer)) {
    CVBufferSetAttachment(buffer, kCVImageBufferTransferFunctionKey, name,
                          kCVAttachmentMode_ShouldPropagate);
  }
  if (CFStringRef name = MatrixName(colour.matrix)) {
    CVBufferSetAttachment(buffer, kCVImageBufferYCbCrMatrixKey, name,
                          kCVAttachmentMode_ShouldPropagate);
  }
}

void AttachPixelAspectRatio(CVPixelBufferRef buffer, Rational ratio) {
  if (!ratio.is_positive() || ratio == Rational::Of(1, 1)) {
    return;
  }
  const auto horizontal = MakeNumber(ratio.numerator());
  const auto vertical = MakeNumber(ratio.denominator());
  auto aspect = MakeDictionary();
  CFDictionarySetValue(aspect.get(), kCVImageBufferPixelAspectRatioHorizontalSpacingKey,
                       horizontal.get());
  CFDictionarySetValue(aspect.get(), kCVImageBufferPixelAspectRatioVerticalSpacingKey,
                       vertical.get());
  CVBufferSetAttachment(buffer, kCVImageBufferPixelAspectRatioKey, aspect.get(),
                        kCVAttachmentMode_ShouldPropagate);
}

absl::StatusOr<CoreFoundationOwned<CVPixelBufferPoolRef>> CreatePool(OSType format, int32_t width,
                                                                     int32_t height) {
  const auto format_number = MakeNumber(format);
  const auto width_number = MakeNumber(width);
  const auto height_number = MakeNumber(height);
  const auto surface = MakeDictionary();
  auto attributes = MakeDictionary();
  CFDictionarySetValue(attributes.get(), kCVPixelBufferPixelFormatTypeKey, format_number.get());
  CFDictionarySetValue(attributes.get(), kCVPixelBufferWidthKey, width_number.get());
  CFDictionarySetValue(attributes.get(), kCVPixelBufferHeightKey, height_number.get());
  CFDictionarySetValue(attributes.get(), kCVPixelBufferIOSurfacePropertiesKey, surface.get());
  CVPixelBufferPoolRef pool = nullptr;
  const CVReturn created =
      CVPixelBufferPoolCreate(kCFAllocatorDefault, nullptr, attributes.get(), &pool);
  if (created != kCVReturnSuccess || pool == nullptr) {
    return StatusFromOs("CVPixelBufferPoolCreate", created);
  }
  return CoreFoundationOwned<CVPixelBufferPoolRef>(pool);
}

}

absl::StatusOr<SampleBuffer> DecodedVideoSampleFactory::Create(const DecodedVideoFrame& frame,
                                                               Rational pixel_aspect_ratio) {
  const std::optional<DecodedLayout> layout = LayoutOf(frame);
  if (!layout.has_value()) {
    return absl::UnimplementedError("The decoded pixel format has no sample buffer layout");
  }
  if (frame.width <= 0 || frame.height <= 0 || frame.width > kMaxDecodedDimension ||
      frame.height > kMaxDecodedDimension) {
    return absl::InvalidArgumentError("The decoded frame has no usable size");
  }
  if (!frame.presentation_time.is_finite()) {
    return absl::InvalidArgumentError("The decoded frame has no presentation time");
  }
  if (pool_ == nullptr || pool_format_ != layout->format || pool_width_ != frame.width ||
      pool_height_ != frame.height) {
    absl::StatusOr<CoreFoundationOwned<CVPixelBufferPoolRef>> pool =
        CreatePool(layout->format, frame.width, frame.height);
    if (!pool.ok()) {
      return pool.status();
    }
    pool_ = *std::move(pool);
    pool_format_ = layout->format;
    pool_width_ = frame.width;
    pool_height_ = frame.height;
  }
  CVPixelBufferRef raw = nullptr;
  const CVReturn allocated =
      CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool_.get(), &raw);
  if (allocated != kCVReturnSuccess || raw == nullptr) {
    return StatusFromOs("CVPixelBufferPoolCreatePixelBuffer", allocated);
  }
  const CoreFoundationOwned<CVPixelBufferRef> pixels(raw);
  const CVReturn locked = CVPixelBufferLockBaseAddress(pixels.get(), 0);
  if (locked != kCVReturnSuccess) {
    return StatusFromOs("CVPixelBufferLockBaseAddress", locked);
  }
  const absl::Status copied = CopyPixels(frame, *layout, pixels.get());
  CVPixelBufferUnlockBaseAddress(pixels.get(), 0);
  if (!copied.ok()) {
    return copied;
  }
  AttachColour(pixels.get(), frame.color);
  AttachPixelAspectRatio(pixels.get(), pixel_aspect_ratio);
  if (format_ == nullptr ||
      CMVideoFormatDescriptionMatchesImageBuffer(format_.get(), pixels.get()) == 0) {
    CMVideoFormatDescriptionRef format = nullptr;
    const OSStatus described =
        CMVideoFormatDescriptionCreateForImageBuffer(kCFAllocatorDefault, pixels.get(), &format);
    if (described != noErr || format == nullptr) {
      return StatusFromOs("CMVideoFormatDescriptionCreateForImageBuffer", described);
    }
    format_.reset(format);
  }
  const CMSampleTimingInfo timing = {
      .duration = frame.duration.is_finite() && frame.duration > TimeDelta::Zero()
                      ? CMTimeMake(frame.duration.InMicroseconds(), kCoreMediaMicrosecondTimescale)
                      : kCMTimeInvalid,
      .presentationTimeStamp = ToCoreMediaTime(frame.presentation_time),
      .decodeTimeStamp = kCMTimeInvalid,
  };
  CMSampleBufferRef buffer = nullptr;
  const OSStatus status = CMSampleBufferCreateReadyWithImageBuffer(
      kCFAllocatorDefault, pixels.get(), format_.get(), &timing, &buffer);
  if (status != noErr || buffer == nullptr) {
    return StatusFromOs("CMSampleBufferCreateReadyWithImageBuffer", status);
  }
  return SampleBuffer(buffer);
}

absl::StatusOr<AudioFormatDescription> CreateAudioFormatDescription(const StreamInfo& info) {
  const absl::StatusOr<AudioRecord> record = AudioRecordFor(info.codec);
  if (!record.ok()) {
    return record.status();
  }
  const auto* audio = std::get_if<AudioInfo>(&info.format);
  if (audio == nullptr) {
    return absl::InvalidArgumentError("The stream is not an audio stream");
  }
  if (audio->sample_rate <= 0 || audio->channel_count <= 0 || audio->channel_count > 255) {
    return absl::InvalidArgumentError("The audio stream has no sample rate or channel count");
  }
  AudioStreamBasicDescription description = {
      .mSampleRate = static_cast<Float64>(audio->sample_rate),
      .mFormatID = record->format_id,
      .mFormatFlags = 0,
      .mBytesPerPacket = 0,
      .mFramesPerPacket = FramesPerPacket(*record, audio->sample_rate),
      .mBytesPerFrame = 0,
      .mChannelsPerFrame = static_cast<UInt32>(audio->channel_count),
      .mBitsPerChannel = 0,
      .mReserved = 0,
  };
  AudioChannelLayout layout = {
      .mChannelLayoutTag = ChannelLayoutTagFor(audio->channel_count),
      .mChannelBitmap = 0,
      .mNumberChannelDescriptions = 0,
      .mChannelDescriptions = {},
  };
  std::vector<uint8_t> aac_cookie;
  std::span<const uint8_t> cookie;
  if (info.codec == CodecId::kAac) {
    const std::span<const uint8_t> config = info.codec_config.span();
    if (config.size() < 2 || config.size() > kMaxAudioSpecificConfigSize) {
      return absl::InvalidArgumentError("Malformed AudioSpecificConfig");
    }
    aac_cookie = EsDescriptorFor(config);
    cookie = aac_cookie;
  } else if (info.codec == CodecId::kPcm) {
    absl::Status status = ConfigurePcm(audio->sample_format, description);
    if (!status.ok()) {
      return status;
    }
    constexpr uint64_t kCoreAudioSpeakerBits = (uint64_t{1} << 18) - 1;
    if ((audio->channel_mask & ~kCoreAudioSpeakerBits) == 0 &&
        std::popcount(audio->channel_mask) == audio->channel_count) {
      layout.mChannelLayoutTag = kAudioChannelLayoutTag_UseChannelBitmap;
      layout.mChannelBitmap = static_cast<AudioChannelBitmap>(audio->channel_mask);
    }
  } else if (info.codec == CodecId::kAlac) {
    const auto record_bytes = umbra::codec::FindAlacSpecificConfig(info.codec_config.span());
    if (!record_bytes.ok()) {
      return record_bytes.status();
    }
    const auto config = umbra::codec::ParseAlacSpecificConfig(*record_bytes);
    if (!config.ok()) {
      return config.status();
    }
    if (config->sample_rate != description.mSampleRate ||
        config->channel_count != description.mChannelsPerFrame) {
      return absl::InvalidArgumentError("The ALAC configuration does not match the stream format");
    }
    description.mFramesPerPacket = config->frame_length;
    description.mFormatFlags = AlacSourceFlags(config->bit_depth);
    layout.mChannelLayoutTag = kAlacChannelLayouts.at(config->channel_count - 1U);
    cookie = *record_bytes;
  }
  CMAudioFormatDescriptionRef format = nullptr;
  const OSStatus status = CMAudioFormatDescriptionCreate(
      kCFAllocatorDefault, &description, sizeof(layout), &layout, cookie.size(),
      cookie.empty() ? nullptr : cookie.data(), nullptr, &format);
  if (status != noErr) {
    return StatusFromOs("CMAudioFormatDescriptionCreate", status);
  }
  return AudioFormatDescription(format);
}

absl::StatusOr<SampleBuffer> CreateAudioSampleBuffer(const EncodedSample& sample,
                                                     const StreamInfo& info,
                                                     CMAudioFormatDescriptionRef format) {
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
  const absl::StatusOr<AudioRecord> record = AudioRecordFor(info.codec);
  if (!record.ok()) {
    return record.status();
  }
  size_t offset = 0;
  if (info.codec == CodecId::kAac && info.aac_framing == AacFraming::kAdts) {
    const absl::StatusOr<std::span<const uint8_t>> raw = StripAdts(sample.data.span());
    if (!raw.ok()) {
      return raw.status();
    }
    offset = sample.data.size() - raw->size();
  }
  const size_t size = sample.data.size() - offset;
  const auto* description = CMAudioFormatDescriptionGetStreamBasicDescription(format);
  if (description == nullptr || description->mFormatID != record->format_id) {
    return absl::InvalidArgumentError("The sample does not match the audio format description");
  }
  CMItemCount packet_count = 1;
  if (info.codec == CodecId::kPcm) {
    const UInt32 frame_size = description->mBytesPerFrame;
    if (frame_size == 0 || size % frame_size != 0 ||
        size / frame_size > static_cast<size_t>(std::numeric_limits<CMItemCount>::max())) {
      return absl::InvalidArgumentError("The PCM sample must hold whole frames");
    }
    packet_count = static_cast<CMItemCount>(size / frame_size);
  } else if (size > std::numeric_limits<UInt32>::max()) {
    return absl::InvalidArgumentError("The compressed audio packet is too large");
  }
  absl::StatusOr<CoreFoundationOwned<CMBlockBufferRef>> block = WrapBytes(sample.data);
  if (!block.ok()) {
    return block.status();
  }
  CMBlockBufferRef window = nullptr;
  if (offset != 0) {
    const OSStatus sliced = CMBlockBufferCreateWithBufferReference(
        kCFAllocatorDefault, block->get(), offset, size, 0, &window);
    if (sliced != noErr) {
      return StatusFromOs("CMBlockBufferCreateWithBufferReference", sliced);
    }
    block->reset(window);
  }
  const CMTime pts = ToCoreMediaTime(sample.pts);
  const CMTime duration =
      info.codec == CodecId::kAlac
          ? ShortAlacPacketDuration(sample.duration, info, description->mFramesPerPacket)
          : kCMTimeInvalid;
  if (CMTIME_IS_VALID(duration)) {
    return CreateTimedAudioPacket(block->get(), format, size, pts, duration);
  }
  const AudioStreamPacketDescription packet = {
      .mStartOffset = 0, .mVariableFramesInPacket = 0, .mDataByteSize = static_cast<UInt32>(size)};
  CMSampleBufferRef buffer = nullptr;
  const OSStatus status = CMAudioSampleBufferCreateReadyWithPacketDescriptions(
      kCFAllocatorDefault, block->get(), format, packet_count, pts,
      info.codec == CodecId::kPcm ? nullptr : &packet, &buffer);
  if (status != noErr) {
    return StatusFromOs("CMAudioSampleBufferCreateReadyWithPacketDescriptions", status);
  }
  return SampleBuffer(buffer);
}

}
