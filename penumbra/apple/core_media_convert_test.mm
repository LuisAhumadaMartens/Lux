#include "penumbra/apple/core_media_convert.h"

#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"

namespace penumbra::apple {
namespace {

struct Clip {
  StreamInfo info;
  std::vector<EncodedSample> samples;
};

Clip LoadClip(const std::string& name) {
  std::ifstream file(std::string(LUX_DECODE_FIXTURE_DIR) + "/" + name, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << name;
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  umbra::demux::test::RecordingOutput output;
  umbra::demux::Mp4Demuxer demuxer(output);
  const auto result = umbra::demux::test::DriveBytes(demuxer, bytes, 4096);
  EXPECT_TRUE(result.status.ok()) << result.status;
  Clip clip;
  for (const StreamInfo& stream : output.streams) {
    if (std::holds_alternative<VideoInfo>(stream.format)) {
      clip.info = stream;
      clip.samples = output.SamplesOf(stream.track_id);
      break;
    }
  }
  EXPECT_FALSE(clip.samples.empty()) << name;
  return clip;
}

const VideoInfo& VideoOf(const StreamInfo& info) { return std::get<VideoInfo>(info.format); }

std::vector<uint8_t> BytesOf(CMBlockBufferRef block) {
  if (block == nullptr) {
    return {};
  }
  const size_t size = CMBlockBufferGetDataLength(block);
  std::vector<uint8_t> bytes(size);
  EXPECT_EQ(CMBlockBufferCopyDataBytes(block, 0, size, bytes.data()), noErr);
  return bytes;
}

CFDataRef AtomOf(CMVideoFormatDescriptionRef format, const char* name) {
  const auto* const atoms = static_cast<CFDictionaryRef>(CMFormatDescriptionGetExtension(
      format, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms));
  if (atoms == nullptr) {
    return nullptr;
  }
  const CoreFoundationOwned<CFStringRef> key(
      CFStringCreateWithCString(kCFAllocatorDefault, name, kCFStringEncodingASCII));
  return static_cast<CFDataRef>(CFDictionaryGetValue(atoms, key.get()));
}

TEST(CoreMediaTimeTest, MicrosecondsRoundTrip) {
  for (const int64_t micros :
       {int64_t{0}, int64_t{1}, int64_t{-1}, int64_t{33'366'667}, int64_t{7'200'000'000}}) {
    const CMTime time = ToCoreMediaTime(MediaTime::FromMicroseconds(micros));
    EXPECT_TRUE(CMTIME_IS_NUMERIC(time));
    EXPECT_EQ(FromCoreMediaTime(time).InMicroseconds(), micros);
  }
}

TEST(CoreMediaTimeTest, SpecialValuesMapToTheirCounterparts) {
  EXPECT_FALSE(CMTIME_IS_VALID(ToCoreMediaTime(MediaTime::Unknown())));
  EXPECT_TRUE(CMTIME_IS_POSITIVE_INFINITY(ToCoreMediaTime(MediaTime::Infinite())));
  EXPECT_TRUE(CMTIME_IS_NEGATIVE_INFINITY(ToCoreMediaTime(MediaTime::NegativeInfinite())));
  EXPECT_TRUE(FromCoreMediaTime(kCMTimeInvalid).is_unknown());
  EXPECT_TRUE(FromCoreMediaTime(kCMTimeIndefinite).is_unknown());
  EXPECT_TRUE(FromCoreMediaTime(kCMTimePositiveInfinity).is_infinite());
  EXPECT_GT(FromCoreMediaTime(kCMTimePositiveInfinity), MediaTime::Zero());
  EXPECT_LT(FromCoreMediaTime(kCMTimeNegativeInfinity), MediaTime::Zero());
}

TEST(CoreMediaTimeTest, FromCoreMediaTimeRoundsToTheNearestMicrosecond) {
  EXPECT_EQ(FromCoreMediaTime(CMTimeMake(1, 90'000)).InMicroseconds(), 11);
  EXPECT_EQ(FromCoreMediaTime(CMTimeMake(2, 3)).InMicroseconds(), 666'667);
  EXPECT_EQ(FromCoreMediaTime(CMTimeMake(-2, 3)).InMicroseconds(), -666'667);
}

TEST(CoreMediaTimeTest, TimestampKeepsItsTimeBaseExactly) {
  const CMTime time =
      ToCoreMediaTime(Timestamp{.value = 270'000, .time_base = Rational::Of(1, 90'000)});
  EXPECT_EQ(time.value, 270'000);
  EXPECT_EQ(time.timescale, 90'000);
  const CMTime ntsc =
      ToCoreMediaTime(Timestamp{.value = 5, .time_base = Rational::Of(1001, 30'000)});
  EXPECT_EQ(ntsc.value, 5005);
  EXPECT_EQ(ntsc.timescale, 30'000);
}

TEST(CoreMediaTimeTest, TimestampWithAnOversizedTimeBaseFallsBackToMicroseconds) {
  const CMTime time = ToCoreMediaTime(
      Timestamp{.value = 3'000'000'000, .time_base = Rational::Of(1, 3'000'000'000)});
  EXPECT_EQ(time.timescale, kCoreMediaMicrosecondTimescale);
  EXPECT_EQ(time.value, 1'000'000);
}

TEST(CoreMediaTimeTest, UnknownTimestampIsInvalid) {
  EXPECT_FALSE(CMTIME_IS_VALID(ToCoreMediaTime(Timestamp{})));
}

struct CodecCase {
  const char* fixture;
  CodecId codec;
  FourCharCode type;
  const char* atom;
};

class VideoFormatDescriptionTest : public testing::TestWithParam<CodecCase> {};

TEST_P(VideoFormatDescriptionTest, CarriesTheCodecRecordAndTheSize) {
  const Clip clip = LoadClip(GetParam().fixture);
  ASSERT_EQ(clip.info.codec, GetParam().codec);
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  EXPECT_EQ(CMFormatDescriptionGetMediaType(format->get()), kCMMediaType_Video);
  EXPECT_EQ(CMFormatDescriptionGetMediaSubType(format->get()), GetParam().type);
  const CMVideoDimensions size = CMVideoFormatDescriptionGetDimensions(format->get());
  EXPECT_EQ(size.width, VideoOf(clip.info).coded_width);
  EXPECT_EQ(size.height, VideoOf(clip.info).coded_height);
  CFDataRef record = AtomOf(format->get(), GetParam().atom);
  ASSERT_NE(record, nullptr);
  ASSERT_EQ(static_cast<size_t>(CFDataGetLength(record)), clip.info.codec_config.size());
  EXPECT_EQ(memcmp(CFDataGetBytePtr(record), clip.info.codec_config.data(),
                   clip.info.codec_config.size()),
            0);
}

INSTANTIATE_TEST_SUITE_P(
    Codecs, VideoFormatDescriptionTest,
    testing::Values(
        CodecCase{"h264_high_bframes.mp4", CodecId::kH264, kCMVideoCodecType_H264, "avcC"},
        CodecCase{"hevc_main_bframes.mp4", CodecId::kHevc, kCMVideoCodecType_HEVC, "hvcC"},
        CodecCase{"hevc_main10_bframes.mp4", CodecId::kHevc, kCMVideoCodecType_HEVC, "hvcC"},
        CodecCase{"av1_main.mp4", CodecId::kAv1, kCMVideoCodecType_AV1, "av1C"}));

TEST(VideoFormatDescriptionTest, ColourAndAspectRatioAreDescribed) {
  Clip clip = LoadClip("h264_high_bframes.mp4");
  VideoInfo video = VideoOf(clip.info);
  video.color = {.primaries = 9,
                 .transfer = 16,
                 .matrix = 9,
                 .full_range = true,
                 .range_specified = true,
                 .chroma_siting = ChromaSiting::kUnspecified};
  video.sample_aspect_ratio = Rational::Of(4, 3);
  clip.info.format = video;
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const auto text = [&](CFStringRef key) {
    return static_cast<CFStringRef>(CMFormatDescriptionGetExtension(format->get(), key));
  };
  EXPECT_TRUE(CFEqual(text(kCMFormatDescriptionExtension_ColorPrimaries),
                      kCMFormatDescriptionColorPrimaries_ITU_R_2020));
  EXPECT_TRUE(CFEqual(text(kCMFormatDescriptionExtension_TransferFunction),
                      kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ));
  EXPECT_TRUE(CFEqual(text(kCMFormatDescriptionExtension_YCbCrMatrix),
                      kCMFormatDescriptionYCbCrMatrix_ITU_R_2020));
  EXPECT_EQ(
      CMFormatDescriptionGetExtension(format->get(), kCMFormatDescriptionExtension_FullRangeVideo),
      kCFBooleanTrue);
  const auto* const aspect = static_cast<CFDictionaryRef>(CMFormatDescriptionGetExtension(
      format->get(), kCMFormatDescriptionExtension_PixelAspectRatio));
  ASSERT_NE(aspect, nullptr);
  int64_t horizontal = 0;
  int64_t vertical = 0;
  CFNumberGetValue(static_cast<CFNumberRef>(CFDictionaryGetValue(
                       aspect, kCMFormatDescriptionKey_PixelAspectRatioHorizontalSpacing)),
                   kCFNumberSInt64Type, &horizontal);
  CFNumberGetValue(static_cast<CFNumberRef>(CFDictionaryGetValue(
                       aspect, kCMFormatDescriptionKey_PixelAspectRatioVerticalSpacing)),
                   kCFNumberSInt64Type, &vertical);
  EXPECT_EQ(horizontal, 4);
  EXPECT_EQ(vertical, 3);
}

TEST(VideoFormatDescriptionTest, UnspecifiedColourAddsNoExtensions) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  EXPECT_EQ(
      CMFormatDescriptionGetExtension(format->get(), kCMFormatDescriptionExtension_ColorPrimaries),
      nullptr);
  EXPECT_EQ(CMFormatDescriptionGetExtension(format->get(),
                                            kCMFormatDescriptionExtension_PixelAspectRatio),
            nullptr);
}

TEST(VideoFormatDescriptionTest, RejectsWhatItCannotDescribe) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  StreamInfo vp9 = clip.info;
  vp9.codec = CodecId::kVp9;
  EXPECT_EQ(CreateVideoFormatDescription(vp9).status().code(), absl::StatusCode::kUnimplemented);
  StreamInfo audio = clip.info;
  audio.format = AudioInfo{};
  EXPECT_EQ(CreateVideoFormatDescription(audio).status().code(),
            absl::StatusCode::kInvalidArgument);
  StreamInfo no_record = clip.info;
  no_record.codec_config = {};
  EXPECT_EQ(CreateVideoFormatDescription(no_record).status().code(),
            absl::StatusCode::kInvalidArgument);
  StreamInfo no_size = clip.info;
  VideoInfo video = VideoOf(clip.info);
  video.coded_width = 0;
  no_size.format = video;
  EXPECT_EQ(CreateVideoFormatDescription(no_size).status().code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(VideoSampleBufferTest, CarriesTimingAndSyncAttachments) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  size_t key_frames = 0;
  for (const EncodedSample& sample : clip.samples) {
    const auto buffer = CreateVideoSampleBuffer(sample, clip.info, format->get());
    ASSERT_TRUE(buffer.ok()) << buffer.status();
    EXPECT_EQ(CMSampleBufferGetNumSamples(buffer->get()), 1);
    EXPECT_EQ(CMSampleBufferGetTotalSampleSize(buffer->get()), sample.data.size());
    EXPECT_EQ(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(buffer->get()),
                            ToCoreMediaTime(sample.pts)),
              0);
    EXPECT_EQ(
        CMTimeCompare(CMSampleBufferGetDecodeTimeStamp(buffer->get()), ToCoreMediaTime(sample.dts)),
        0);
    EXPECT_EQ(
        CMTimeCompare(CMSampleBufferGetDuration(buffer->get()), ToCoreMediaTime(sample.duration)),
        0);
    EXPECT_EQ(CMSampleBufferGetFormatDescription(buffer->get()), format->get());
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(buffer->get(), 0);
    bool not_sync = false;
    if (attachments != nullptr && CFArrayGetCount(attachments) > 0) {
      const auto* const entry =
          static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0));
      not_sync = CFDictionaryGetValue(entry, kCMSampleAttachmentKey_NotSync) == kCFBooleanTrue;
    }
    EXPECT_EQ(not_sync, !sample.key_frame);
    key_frames += sample.key_frame ? 1 : 0;
  }
  EXPECT_GE(key_frames, 1U);
  EXPECT_LT(key_frames, clip.samples.size());
}

TEST(VideoSampleBufferTest, SharesTheSampleBytesWithoutCopying) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const EncodedSample& sample = clip.samples.front();
  const auto buffer = CreateVideoSampleBuffer(sample, clip.info, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  CMBlockBufferRef block = CMSampleBufferGetDataBuffer(buffer->get());
  ASSERT_NE(block, nullptr);
  std::array<char*, 1> data = {nullptr};
  size_t length_at_offset = 0;
  ASSERT_EQ(CMBlockBufferGetDataPointer(block, 0, &length_at_offset, nullptr, data.data()), noErr);
  EXPECT_EQ(static_cast<const void*>(data[0]), static_cast<const void*>(sample.data.data()));
  EXPECT_EQ(length_at_offset, sample.data.size());
}

TEST(VideoSampleBufferTest, KeepsTheBytesAliveUntilTheBufferIsReleased) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const std::vector<uint8_t> original(clip.samples.front().data.span().begin(),
                                      clip.samples.front().data.span().end());
  auto owner = std::make_shared<std::vector<uint8_t>>(original);
  const std::weak_ptr<std::vector<uint8_t>> watcher = owner;
  EncodedSample sample = clip.samples.front();
  sample.data = SharedBytes::Wrap(owner, *owner);
  owner.reset();
  auto buffer = CreateVideoSampleBuffer(sample, clip.info, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  sample.data = {};
  EXPECT_FALSE(watcher.expired());
  EXPECT_EQ(BytesOf(CMSampleBufferGetDataBuffer(buffer->get())), original);
  buffer->reset();
  EXPECT_TRUE(watcher.expired());
}

TEST(VideoSampleBufferTest, ConvertsAnnexBToTheRecordLengthSize) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  StreamInfo annex_b = clip.info;
  annex_b.nal_unit_framing = NalUnitFraming::kAnnexB;
  EncodedSample sample = clip.samples.front();
  sample.data = SharedBytes::Copy(std::vector<uint8_t>{0, 0, 0,    1,    0x67, 0x64, 0x41, 0,
                                                       0, 0, 1,    0x68, 0xEE, 0x3C, 0x80, 0,
                                                       0, 1, 0x65, 0x88, 0x84, 0x00, 0x00, 0x00});
  const auto buffer = CreateVideoSampleBuffer(sample, annex_b, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  const size_t length_size = size_t{static_cast<uint8_t>(clip.info.codec_config.span()[4] & 3)} + 1;
  ASSERT_EQ(length_size, 4U);
  const std::vector<uint8_t> expected = {0, 0, 0, 3,    0x67, 0x64, 0x41, 0,
                                         0, 0, 4, 0x68, 0xEE, 0x3C, 0x80, 0,
                                         0, 0, 3, 0x65, 0x88, 0x84};
  EXPECT_EQ(BytesOf(CMSampleBufferGetDataBuffer(buffer->get())), expected);
}

TEST(VideoSampleBufferTest, RejectsAnnexBWithoutStartCodes) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  StreamInfo annex_b = clip.info;
  annex_b.nal_unit_framing = NalUnitFraming::kAnnexB;
  EncodedSample sample = clip.samples.front();
  sample.data = SharedBytes::Copy(std::vector<uint8_t>{0x65, 0x88, 0x84});
  EXPECT_EQ(CreateVideoSampleBuffer(sample, annex_b, format->get()).status().code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(VideoSampleBufferTest, RejectsSamplesItCannotEnqueue) {
  const Clip clip = LoadClip("h264_high_bframes.mp4");
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  EncodedSample encrypted = clip.samples.front();
  encrypted.encryption = EncryptionInfo{};
  EXPECT_EQ(CreateVideoSampleBuffer(encrypted, clip.info, format->get()).status().code(),
            absl::StatusCode::kUnimplemented);
  EncodedSample empty = clip.samples.front();
  empty.data = {};
  EXPECT_EQ(CreateVideoSampleBuffer(empty, clip.info, format->get()).status().code(),
            absl::StatusCode::kInvalidArgument);
  EncodedSample untimed = clip.samples.front();
  untimed.pts = {};
  EXPECT_EQ(CreateVideoSampleBuffer(untimed, clip.info, format->get()).status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(CreateVideoSampleBuffer(clip.samples.front(), clip.info, nullptr).status().code(),
            absl::StatusCode::kInvalidArgument);
}

struct DecodeCounter {
  std::atomic<int> frames{0};
  std::atomic<int> failures{0};
  std::atomic<size_t> width{0};
  std::atomic<size_t> height{0};
};

void CountFrame(void* reference, [[maybe_unused]] void* source, OSStatus status,
                [[maybe_unused]] VTDecodeInfoFlags flags, CVImageBufferRef image,
                [[maybe_unused]] CMTime pts, [[maybe_unused]] CMTime duration) {
  auto* counter = static_cast<DecodeCounter*>(reference);
  if (status != noErr || image == nullptr) {
    counter->failures.fetch_add(1);
    return;
  }
  counter->width = CVPixelBufferGetWidth(image);
  counter->height = CVPixelBufferGetHeight(image);
  counter->frames.fetch_add(1);
}

class VideoToolboxDecodeTest : public testing::TestWithParam<const char*> {};

TEST_P(VideoToolboxDecodeTest, DecodesEverySampleOfTheClip) {
  const Clip clip = LoadClip(GetParam());
  const auto format = CreateVideoFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  DecodeCounter counter;
  const VTDecompressionOutputCallbackRecord callback = {.decompressionOutputCallback = CountFrame,
                                                        .decompressionOutputRefCon = &counter};
  VTDecompressionSessionRef session = nullptr;
  const OSStatus created = VTDecompressionSessionCreate(kCFAllocatorDefault, format->get(), nullptr,
                                                        nullptr, &callback, &session);
  if (created != noErr) {
    GTEST_SKIP() << "VideoToolbox cannot decode this codec here: " << created;
  }
  for (const EncodedSample& sample : clip.samples) {
    const auto buffer = CreateVideoSampleBuffer(sample, clip.info, format->get());
    ASSERT_TRUE(buffer.ok()) << buffer.status();
    VTDecodeInfoFlags flags = 0;
    ASSERT_EQ(VTDecompressionSessionDecodeFrame(session, buffer->get(), 0, nullptr, &flags), noErr);
  }
  ASSERT_EQ(VTDecompressionSessionFinishDelayedFrames(session), noErr);
  ASSERT_EQ(VTDecompressionSessionWaitForAsynchronousFrames(session), noErr);
  VTDecompressionSessionInvalidate(session);
  CFRelease(session);
  EXPECT_EQ(counter.failures.load(), 0);
  EXPECT_EQ(counter.frames.load(), static_cast<int>(clip.samples.size()));
  EXPECT_EQ(counter.width.load(), static_cast<size_t>(VideoOf(clip.info).coded_width));
  EXPECT_EQ(counter.height.load(), static_cast<size_t>(VideoOf(clip.info).coded_height));
}

INSTANTIATE_TEST_SUITE_P(Clips, VideoToolboxDecodeTest,
                         testing::Values("h264_high_bframes.mp4", "hevc_main_bframes.mp4"));

constexpr size_t kRowPadding = 3;

uint16_t LumaAt(size_t x, size_t y, uint16_t mask) {
  return static_cast<uint16_t>(((x * 7) + (y * 13) + 1) & mask);
}

uint16_t BlueAt(size_t x, size_t y, uint16_t mask) {
  return static_cast<uint16_t>(((x * 5) + (y * 3) + 40) & mask);
}

uint16_t RedAt(size_t x, size_t y, uint16_t mask) {
  return static_cast<uint16_t>(((x * 11) + (y * 9) + 90) & mask);
}

struct PictureLayout {
  PixelFormat format = PixelFormat::kI420;
  size_t sample_bytes = 1;
  bool planar = true;
  int shift = 0;
  uint16_t mask = 0xFF;
};

PictureLayout LayoutFor(PixelFormat format) {
  switch (format) {
    case PixelFormat::kNv12:
      return {.format = format, .sample_bytes = 1, .planar = false, .shift = 0, .mask = 0xFF};
    case PixelFormat::kI010:
      return {.format = format, .sample_bytes = 2, .planar = true, .shift = 0, .mask = 0x3FF};
    case PixelFormat::kP010:
      return {.format = format, .sample_bytes = 2, .planar = false, .shift = 6, .mask = 0x3FF};
    default:
      return {.format = format, .sample_bytes = 1, .planar = true, .shift = 0, .mask = 0xFF};
  }
}

void PutSample(std::vector<uint8_t>& bytes, size_t offset, uint16_t value, size_t sample_bytes) {
  bytes[offset] = static_cast<uint8_t>(value & 0xFF);
  if (sample_bytes == 2) {
    bytes[offset + 1] = static_cast<uint8_t>(value >> 8);
  }
}

DecodedVideoFrame MakePicture(PixelFormat format, size_t width, size_t height) {
  const PictureLayout layout = LayoutFor(format);
  const size_t chroma_width = (width + 1) / 2;
  const size_t chroma_height = (height + 1) / 2;
  const size_t luma_stride = (width + kRowPadding) * layout.sample_bytes;
  const size_t chroma_samples = layout.planar ? chroma_width : chroma_width * 2;
  const size_t chroma_stride = (chroma_samples + kRowPadding) * layout.sample_bytes;
  const size_t luma_size = luma_stride * height;
  const size_t chroma_size = chroma_stride * chroma_height;
  auto bytes = std::make_shared<std::vector<uint8_t>>(luma_size + (chroma_size * 2), uint8_t{0xEE});
  for (size_t y = 0; y < height; ++y) {
    for (size_t x = 0; x < width; ++x) {
      PutSample(*bytes, (y * luma_stride) + (x * layout.sample_bytes),
                static_cast<uint16_t>(LumaAt(x, y, layout.mask) << layout.shift),
                layout.sample_bytes);
    }
  }
  for (size_t y = 0; y < chroma_height; ++y) {
    for (size_t x = 0; x < chroma_width; ++x) {
      const auto blue = static_cast<uint16_t>(BlueAt(x, y, layout.mask) << layout.shift);
      const auto red = static_cast<uint16_t>(RedAt(x, y, layout.mask) << layout.shift);
      const size_t row = luma_size + (y * chroma_stride);
      if (layout.planar) {
        PutSample(*bytes, row + (x * layout.sample_bytes), blue, layout.sample_bytes);
        PutSample(*bytes, row + chroma_size + (x * layout.sample_bytes), red, layout.sample_bytes);
      } else {
        PutSample(*bytes, row + (x * 2 * layout.sample_bytes), blue, layout.sample_bytes);
        PutSample(*bytes, row + (((x * 2) + 1) * layout.sample_bytes), red, layout.sample_bytes);
      }
    }
  }
  const std::span<const uint8_t> view(*bytes);
  DecodedVideoFrame frame;
  frame.presentation_time = MediaTime::FromMicroseconds(1'250'000);
  frame.duration = TimeDelta::FromMicroseconds(40'000);
  frame.width = static_cast<int32_t>(width);
  frame.height = static_cast<int32_t>(height);
  frame.format = format;
  frame.planes[0] = {.data = view.data(), .stride = static_cast<int32_t>(luma_stride)};
  frame.planes[1] = {.data = view.subspan(luma_size).data(),
                     .stride = static_cast<int32_t>(chroma_stride)};
  if (layout.planar) {
    frame.planes[2] = {.data = view.subspan(luma_size + chroma_size).data(),
                       .stride = static_cast<int32_t>(chroma_stride)};
  }
  frame.storage = std::move(bytes);
  return frame;
}

uint16_t SampleAt(CVPixelBufferRef pixels, size_t plane, size_t row, size_t index,
                  size_t sample_bytes) {
  const size_t stride = CVPixelBufferGetBytesPerRowOfPlane(pixels, plane);
  const std::span<const uint8_t> bytes(
      static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pixels, plane)),
      stride * CVPixelBufferGetHeightOfPlane(pixels, plane));
  const size_t offset = (row * stride) + (index * sample_bytes);
  if (sample_bytes == 1) {
    return bytes[offset];
  }
  return static_cast<uint16_t>(bytes[offset] | (bytes[offset + 1] << 8));
}

void ExpectLumaSamples(CVPixelBufferRef pixels, size_t width, size_t height, size_t sample_bytes,
                       int shift, uint16_t mask) {
  for (size_t y = 0; y < height; ++y) {
    for (size_t x = 0; x < width; ++x) {
      EXPECT_EQ(SampleAt(pixels, 0, y, x, sample_bytes), LumaAt(x, y, mask) << shift)
          << x << "," << y;
    }
  }
}

void ExpectChromaSamples(CVPixelBufferRef pixels, size_t width, size_t height, size_t sample_bytes,
                         int shift, uint16_t mask) {
  for (size_t y = 0; y < (height + 1) / 2; ++y) {
    for (size_t x = 0; x < (width + 1) / 2; ++x) {
      EXPECT_EQ(SampleAt(pixels, 1, y, x * 2, sample_bytes), BlueAt(x, y, mask) << shift)
          << x << "," << y;
      EXPECT_EQ(SampleAt(pixels, 1, y, (x * 2) + 1, sample_bytes), RedAt(x, y, mask) << shift)
          << x << "," << y;
    }
  }
}

void ExpectPixelBufferLayout(CVPixelBufferRef pixels, size_t width, size_t height, OSType format) {
  EXPECT_EQ(CVPixelBufferGetPixelFormatType(pixels), format);
  EXPECT_EQ(CVPixelBufferGetWidth(pixels), width);
  EXPECT_EQ(CVPixelBufferGetHeight(pixels), height);
  EXPECT_NE(CVPixelBufferGetIOSurface(pixels), nullptr);
}

void ExpectPicture(CMSampleBufferRef buffer, size_t width, size_t height, OSType format,
                   size_t sample_bytes, int shift, uint16_t mask) {
  CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(buffer);
  ASSERT_NE(pixels, nullptr);
  ExpectPixelBufferLayout(pixels, width, height, format);
  ASSERT_EQ(CVPixelBufferGetPlaneCount(pixels), 2U);
  ASSERT_EQ(CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly), kCVReturnSuccess);
  ExpectLumaSamples(pixels, width, height, sample_bytes, shift, mask);
  ExpectChromaSamples(pixels, width, height, sample_bytes, shift, mask);
  CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
}

void ExpectPixelFormat(CMSampleBufferRef buffer, OSType format) {
  CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(buffer);
  ASSERT_NE(pixels, nullptr);
  EXPECT_EQ(CVPixelBufferGetPixelFormatType(pixels), format);
}

TEST(DecodedVideoSampleTest, InterleavesPlanarChromaIntoASurfaceBackedPicture) {
  DecodedVideoSampleFactory factory;
  const auto buffer = factory.Create(MakePicture(PixelFormat::kI420, 37, 21), Rational::Of(1, 1));
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  ExpectPicture(buffer->get(), 37, 21, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, 1, 0, 0xFF);
  EXPECT_EQ(FromCoreMediaTime(CMSampleBufferGetOutputPresentationTimeStamp(buffer->get())),
            MediaTime::FromMicroseconds(1'250'000));
  EXPECT_EQ(FromCoreMediaTime(CMSampleBufferGetOutputDuration(buffer->get())),
            MediaTime::FromMicroseconds(40'000));
  EXPECT_TRUE(CMSampleBufferDataIsReady(buffer->get()));
  CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(buffer->get(), 0);
  if (attachments != nullptr && CFArrayGetCount(attachments) > 0) {
    const auto* entry = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0));
    EXPECT_FALSE(CFDictionaryContainsKey(entry, kCMSampleAttachmentKey_NotSync));
  }
}

TEST(DecodedVideoSampleTest, CopiesABiplanarPictureAsItIs) {
  DecodedVideoSampleFactory factory;
  const auto buffer = factory.Create(MakePicture(PixelFormat::kNv12, 16, 8), Rational::Of(1, 1));
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  ExpectPicture(buffer->get(), 16, 8, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, 1, 0, 0xFF);
}

TEST(DecodedVideoSampleTest, MovesTenBitSamplesToTheHighBits) {
  DecodedVideoSampleFactory factory;
  const auto planar = factory.Create(MakePicture(PixelFormat::kI010, 37, 21), Rational::Of(1, 1));
  ASSERT_TRUE(planar.ok()) << planar.status();
  ExpectPicture(planar->get(), 37, 21, kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange, 2, 6,
                0x3FF);
  const auto biplanar = factory.Create(MakePicture(PixelFormat::kP010, 16, 8), Rational::Of(1, 1));
  ASSERT_TRUE(biplanar.ok()) << biplanar.status();
  ExpectPicture(biplanar->get(), 16, 8, kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange, 2, 6,
                0x3FF);
}

TEST(DecodedVideoSampleTest, AFullRangePictureKeepsItsRange) {
  DecodedVideoSampleFactory factory;
  DecodedVideoFrame eight = MakePicture(PixelFormat::kI420, 16, 8);
  eight.color.range_specified = true;
  eight.color.full_range = true;
  const auto first = factory.Create(eight, Rational::Of(1, 1));
  ASSERT_TRUE(first.ok()) << first.status();
  ExpectPixelFormat(first->get(), kCVPixelFormatType_420YpCbCr8BiPlanarFullRange);
  DecodedVideoFrame ten = MakePicture(PixelFormat::kI010, 16, 8);
  ten.color.range_specified = true;
  ten.color.full_range = true;
  const auto second = factory.Create(ten, Rational::Of(1, 1));
  ASSERT_TRUE(second.ok()) << second.status();
  ExpectPixelFormat(second->get(), kCVPixelFormatType_420YpCbCr10BiPlanarFullRange);
  eight.color.range_specified = false;
  const auto third = factory.Create(eight, Rational::Of(1, 1));
  ASSERT_TRUE(third.ok()) << third.status();
  ExpectPixelFormat(third->get(), kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
}

TEST(DecodedVideoSampleTest, CarriesTheColourAndThePixelAspectRatio) {
  DecodedVideoSampleFactory factory;
  DecodedVideoFrame frame = MakePicture(PixelFormat::kI010, 16, 8);
  frame.color.primaries = 9;
  frame.color.transfer = 16;
  frame.color.matrix = 9;
  const auto buffer = factory.Create(frame, Rational::Of(4, 3));
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(buffer->get());
  ASSERT_NE(format, nullptr);
  const auto extension_is = [format](CFStringRef key, CFStringRef expected) {
    CFTypeRef value = CMFormatDescriptionGetExtension(format, key);
    return value != nullptr && CFEqual(value, expected) != 0;
  };
  EXPECT_TRUE(extension_is(kCMFormatDescriptionExtension_ColorPrimaries,
                           kCMFormatDescriptionColorPrimaries_ITU_R_2020));
  EXPECT_TRUE(extension_is(kCMFormatDescriptionExtension_TransferFunction,
                           kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ));
  EXPECT_TRUE(extension_is(kCMFormatDescriptionExtension_YCbCrMatrix,
                           kCMFormatDescriptionYCbCrMatrix_ITU_R_2020));
  const auto* aspect = static_cast<CFDictionaryRef>(
      CMFormatDescriptionGetExtension(format, kCMFormatDescriptionExtension_PixelAspectRatio));
  ASSERT_NE(aspect, nullptr);
  int64_t horizontal = 0;
  int64_t vertical = 0;
  ASSERT_TRUE(
      CFNumberGetValue(static_cast<CFNumberRef>(CFDictionaryGetValue(
                           aspect, kCMFormatDescriptionKey_PixelAspectRatioHorizontalSpacing)),
                       kCFNumberSInt64Type, &horizontal));
  ASSERT_TRUE(
      CFNumberGetValue(static_cast<CFNumberRef>(CFDictionaryGetValue(
                           aspect, kCMFormatDescriptionKey_PixelAspectRatioVerticalSpacing)),
                       kCFNumberSInt64Type, &vertical));
  EXPECT_EQ(horizontal, 4);
  EXPECT_EQ(vertical, 3);
}

TEST(DecodedVideoSampleTest, KeepsOneFormatUntilThePictureChanges) {
  DecodedVideoSampleFactory factory;
  const auto first = factory.Create(MakePicture(PixelFormat::kI420, 16, 8), Rational::Of(1, 1));
  const auto second = factory.Create(MakePicture(PixelFormat::kI420, 16, 8), Rational::Of(1, 1));
  const auto third = factory.Create(MakePicture(PixelFormat::kI420, 32, 8), Rational::Of(1, 1));
  ASSERT_TRUE(first.ok() && second.ok() && third.ok());
  EXPECT_EQ(CMSampleBufferGetFormatDescription(first->get()),
            CMSampleBufferGetFormatDescription(second->get()));
  EXPECT_NE(CMSampleBufferGetFormatDescription(second->get()),
            CMSampleBufferGetFormatDescription(third->get()));
  EXPECT_NE(CMSampleBufferGetImageBuffer(first->get()),
            CMSampleBufferGetImageBuffer(second->get()));
  CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(third->get());
  ASSERT_NE(pixels, nullptr);
  EXPECT_EQ(CVPixelBufferGetWidth(pixels), 32U);
}

TEST(DecodedVideoSampleTest, APictureWithNoDurationEndsWhereItStarts) {
  DecodedVideoSampleFactory factory;
  DecodedVideoFrame frame = MakePicture(PixelFormat::kI420, 16, 8);
  frame.duration = TimeDelta::Unknown();
  const auto buffer = factory.Create(frame, Rational::Of(1, 1));
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  EXPECT_FALSE(CMTIME_IS_NUMERIC(CMSampleBufferGetOutputDuration(buffer->get())));
  EXPECT_EQ(FromCoreMediaTime(CMSampleBufferGetOutputPresentationTimeStamp(buffer->get())),
            frame.presentation_time);
}

TEST(DecodedVideoSampleTest, RefusesUnsupportedFormatsAndInvalidPictureGeometry) {
  DecodedVideoSampleFactory factory;
  const auto code = [&factory](const DecodedVideoFrame& frame) {
    return factory.Create(frame, Rational::Of(1, 1)).status().code();
  };
  DecodedVideoFrame opaque = MakePicture(PixelFormat::kI420, 16, 8);
  opaque.format = PixelFormat::kOpaque;
  EXPECT_EQ(code(opaque), absl::StatusCode::kUnimplemented);
  DecodedVideoFrame unknown = MakePicture(PixelFormat::kI420, 16, 8);
  unknown.format = PixelFormat::kUnknown;
  EXPECT_EQ(code(unknown), absl::StatusCode::kUnimplemented);
  DecodedVideoFrame flat = MakePicture(PixelFormat::kI420, 16, 8);
  flat.height = 0;
  EXPECT_EQ(code(flat), absl::StatusCode::kInvalidArgument);
  DecodedVideoFrame huge = MakePicture(PixelFormat::kI420, 16, 8);
  huge.width = 16385;
  EXPECT_EQ(code(huge), absl::StatusCode::kInvalidArgument);
  DecodedVideoFrame untimed = MakePicture(PixelFormat::kI420, 16, 8);
  untimed.presentation_time = MediaTime::Unknown();
  EXPECT_EQ(code(untimed), absl::StatusCode::kInvalidArgument);
}

TEST(DecodedVideoSampleTest, RefusesMissingPlanesAndInvalidStrides) {
  DecodedVideoSampleFactory factory;
  const auto code = [&factory](const DecodedVideoFrame& frame) {
    return factory.Create(frame, Rational::Of(1, 1)).status().code();
  };
  DecodedVideoFrame missing = MakePicture(PixelFormat::kI420, 16, 8);
  missing.planes[2] = {};
  EXPECT_EQ(code(missing), absl::StatusCode::kInvalidArgument);
  DecodedVideoFrame narrow = MakePicture(PixelFormat::kI420, 16, 8);
  narrow.planes[0].stride = 15;
  EXPECT_EQ(code(narrow), absl::StatusCode::kInvalidArgument);
  DecodedVideoFrame halved = MakePicture(PixelFormat::kNv12, 16, 8);
  halved.planes[1].stride = 15;
  EXPECT_EQ(code(halved), absl::StatusCode::kInvalidArgument);
  DecodedVideoFrame reversed = MakePicture(PixelFormat::kI420, 16, 8);
  reversed.planes[0].stride = -reversed.planes[0].stride;
  EXPECT_EQ(code(reversed), absl::StatusCode::kInvalidArgument);
}

}
}
