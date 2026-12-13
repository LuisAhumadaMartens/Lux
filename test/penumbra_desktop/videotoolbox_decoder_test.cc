#include <CoreMedia/CMFormatDescription.h>
#include <CoreVideo/CVPixelBuffer.h>
#include <CoreVideo/CVPixelBufferIOSurface.h>
#include <VideoToolbox/VTDecompressionSession.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gmock/gmock.h"
#include "gpu_test_environment.h"
#include "gtest/gtest.h"
#include "penumbra/desktop/capability_provider.h"
#include "penumbra/desktop/decode_session.h"
#include "penumbra/desktop/decode_test_util.h"
#include "penumbra/desktop/desktop_component_factory.h"
#include "penumbra/desktop/video/core_video_surface.h"
#include "penumbra/desktop/video/metal_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/surface_path.h"
#include "penumbra/desktop/video/videotoolbox_support.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "test/penumbra_desktop/videotoolbox_session_observer.h"

namespace penumbra::desktop {
namespace {

using decode_test::ClipStream;
using decode_test::DecodeOutput;
using decode_test::Load;
using decode_test::Session;
using ::testing::IsEmpty;

constexpr size_t kFramesPerFixture = 24;
constexpr int kMaxSampleDifference = 1;
constexpr double kMaxMeanDifference = 0.1;

struct Fixture {
  std::string_view name;
  std::string_view file;
  std::string_view software;
  std::string_view hardware;
  CodecId codec;
  PixelFormat software_format;
  PixelFormat hardware_format;
};

constexpr std::array<Fixture, 5> kFixtures = {{
    {.name = "H264",
     .file = "h264_high_bframes.mp4",
     .software = "ffmpeg.h264",
     .hardware = "videotoolbox.h264",
     .codec = CodecId::kH264,
     .software_format = PixelFormat::kI420,
     .hardware_format = PixelFormat::kNv12},
    {.name = "Hevc",
     .file = "hevc_main_bframes.mp4",
     .software = "ffmpeg.hevc",
     .hardware = "videotoolbox.hevc",
     .codec = CodecId::kHevc,
     .software_format = PixelFormat::kI420,
     .hardware_format = PixelFormat::kNv12},
    {.name = "HevcMain10",
     .file = "hevc_main10_bframes.mp4",
     .software = "ffmpeg.hevc",
     .hardware = "videotoolbox.hevc",
     .codec = CodecId::kHevc,
     .software_format = PixelFormat::kI010,
     .hardware_format = PixelFormat::kP010},
    {.name = "Av1",
     .file = "av1_main.mp4",
     .software = "dav1d",
     .hardware = "videotoolbox.av1",
     .codec = CodecId::kAv1,
     .software_format = PixelFormat::kI420,
     .hardware_format = PixelFormat::kNv12},
    {.name = "Av1Main10",
     .file = "av1_main10.mp4",
     .software = "dav1d",
     .hardware = "videotoolbox.av1",
     .codec = CodecId::kAv1,
     .software_format = PixelFormat::kI010,
     .hardware_format = PixelFormat::kP010},
}};

DesktopDecoderOptions HardwareOptions() {
  DesktopDecoderOptions options;
  options.videotoolbox_frame_wrapper = CoreVideoFrameWrapper();
  return options;
}

struct PlaneSamples {
  std::vector<uint16_t> luma;
  std::vector<uint16_t> chroma;
};

std::span<const uint8_t> PlaneRow(const VideoPlane& plane, size_t row,
                                  size_t length) {
  const auto stride = static_cast<size_t>(plane.stride);
  return std::span(plane.data, (row * stride) + length)
      .subspan(row * stride, length);
}

uint16_t Sample(std::span<const uint8_t> line, size_t column,
                PixelFormat format) {
  if (format == PixelFormat::kI420 || format == PixelFormat::kNv12) {
    return line[column];
  }
  constexpr uint32_t kBitsPerByte = 8;
  constexpr uint32_t kP010Shift = 6;
  const uint32_t word = uint32_t{line[column * 2]} |
                        (uint32_t{line[(column * 2) + 1]} << kBitsPerByte);
  return static_cast<uint16_t>(format == PixelFormat::kP010 ? word >> kP010Shift
                                                            : word);
}

PlaneSamples ReadMappedPlanes(const DecodedVideoFrame& frame) {
  if (frame.width <= 0 || frame.height <= 0) {
    ADD_FAILURE() << "Decoded frame has invalid dimensions";
    return {};
  }
  const bool planar =
      frame.format == PixelFormat::kI420 || frame.format == PixelFormat::kI010;
  const size_t sample_bytes =
      frame.format == PixelFormat::kI010 || frame.format == PixelFormat::kP010
          ? 2
          : 1;
  const auto width = static_cast<size_t>(frame.width);
  const auto height = static_cast<size_t>(frame.height);
  const size_t chroma_width = (width + 1) / 2;
  const size_t chroma_height = (height + 1) / 2;
  const size_t luma_bytes = width * sample_bytes;
  const size_t chroma_bytes = chroma_width * sample_bytes;
  const std::array row_bytes{luma_bytes,
                             planar ? chroma_bytes : chroma_bytes * 2,
                             planar ? chroma_bytes : size_t{0}};
  for (size_t index = 0; index < row_bytes.size(); ++index) {
    const VideoPlane& plane = frame.planes.at(index);
    const size_t minimum_stride = row_bytes.at(index);
    if (minimum_stride != 0 && (plane.data == nullptr ||
                                std::cmp_less(plane.stride, minimum_stride))) {
      ADD_FAILURE() << "Decoded frame has an invalid plane " << index;
      return {};
    }
  }
  PlaneSamples samples;
  samples.luma.reserve(width * height);
  samples.chroma.reserve(chroma_width * chroma_height * 2);
  for (size_t row = 0; row < height; ++row) {
    const auto line = PlaneRow(frame.planes[0], row, luma_bytes);
    for (size_t column = 0; column < width; ++column) {
      samples.luma.push_back(Sample(line, column, frame.format));
    }
  }
  for (size_t row = 0; row < chroma_height; ++row) {
    if (planar) {
      const auto u = PlaneRow(frame.planes[1], row, chroma_bytes);
      const auto v = PlaneRow(frame.planes[2], row, chroma_bytes);
      for (size_t column = 0; column < chroma_width; ++column) {
        samples.chroma.push_back(Sample(u, column, frame.format));
        samples.chroma.push_back(Sample(v, column, frame.format));
      }
    } else {
      const size_t row_samples = chroma_width * 2;
      const auto uv = PlaneRow(frame.planes[1], row, chroma_bytes * 2);
      for (size_t column = 0; column < row_samples; ++column) {
        samples.chroma.push_back(Sample(uv, column, frame.format));
      }
    }
  }
  return samples;
}

PlaneSamples ReadPlanes(const DecodedVideoFrame& frame) {
  if (frame.format != PixelFormat::kOpaque) {
    return ReadMappedPlanes(frame);
  }
  const GpuSurfaceHandle* surface = SurfaceOf(frame);
  EXPECT_NE(surface, nullptr);
  if (surface == nullptr) {
    return {};
  }
  auto mapping = surface->Map();
  EXPECT_TRUE(mapping.ok()) << mapping.status();
  if (!mapping.ok()) {
    return {};
  }
  if (mapping->format != surface->Layout().format ||
      mapping->size.width != frame.width ||
      mapping->size.height != frame.height) {
    ADD_FAILURE()
        << "Mapped frame format or dimensions do not match the surface";
    return {};
  }
  DecodedVideoFrame mapped;
  mapped.format = mapping->format;
  mapped.width = mapping->size.width;
  mapped.height = mapping->size.height;
  mapped.planes = mapping->planes;
  return ReadMappedPlanes(mapped);
}

struct Difference {
  int max = 0;
  double mean = 0.0;
};

template <typename Sample>
Difference Compare(const std::vector<Sample>& left,
                   const std::vector<Sample>& right) {
  Difference result;
  EXPECT_EQ(left.size(), right.size());
  if (left.size() != right.size() || left.empty()) {
    result.max = std::numeric_limits<Sample>::max();
    return result;
  }
  uint64_t total = 0;
  for (size_t index = 0; index < left.size(); ++index) {
    const int difference = std::abs(int{left[index]} - int{right[index]});
    result.max = std::max(result.max, difference);
    total += static_cast<uint64_t>(difference);
  }
  result.mean = static_cast<double>(total) / static_cast<double>(left.size());
  return result;
}

class VideoToolboxDecoderTest : public ::testing::TestWithParam<Fixture> {
 protected:
  void SetUp() override {
    if (!VideoToolboxProbe().IsHardwareDecodeSupported(GetParam().codec)) {
      GTEST_SKIP() << "VideoToolbox has no hardware decoder for this codec";
    }
  }
};

TEST_P(VideoToolboxDecoderTest,
       EmitsCoreVideoSurfacesMatchingTheSoftwareDecode) {
  const Fixture fixture = GetParam();
  const ClipStream stream = Load(fixture.file, StreamType::kVideo);
  const Session software(fixture.software, stream);
  ASSERT_TRUE(software.Status().ok()) << software.Status();
  const DecodeOutput expected = software.Run(stream.samples);
  ASSERT_FALSE(expected.timed_out);
  ASSERT_TRUE(expected.end_of_stream);
  ASSERT_THAT(expected.errors, IsEmpty());
  ASSERT_EQ(expected.video.size(), kFramesPerFixture);

  const auto before = decode_test::ObservedSessions();
  const Session hardware(fixture.hardware, stream, HardwareOptions(), 1,
                         std::make_shared<VideoToolboxProbe>());
  ASSERT_TRUE(hardware.Status().ok()) << hardware.Status();
  const DecodeOutput actual = hardware.Run(stream.samples);
  const auto after = decode_test::ObservedSessions();
  ASSERT_GT(after.created, before.created);
  EXPECT_EQ(after.hardware - before.hardware, after.created - before.created);
  EXPECT_FALSE(actual.timed_out);
  EXPECT_TRUE(actual.end_of_stream);
  EXPECT_THAT(actual.errors, IsEmpty());
  ASSERT_EQ(actual.video.size(), expected.video.size());
  Difference worst_luma;
  Difference worst_chroma;
  for (size_t index = 0; index < actual.video.size(); ++index) {
    SCOPED_TRACE(index);
    const DecodedVideoFrame& frame = actual.video[index];
    EXPECT_EQ(frame.format, PixelFormat::kOpaque);
    const GpuSurfaceHandle* surface = SurfaceOf(frame);
    ASSERT_NE(surface, nullptr);
    EXPECT_EQ(surface->Kind(), SurfaceKind::kCoreVideoPixelBuffer);
    ASSERT_EQ(surface->Layout().format, fixture.hardware_format);
    ASSERT_EQ(expected.video[index].format, fixture.software_format);
    EXPECT_EQ(frame.presentation_time, expected.video[index].presentation_time);
    EXPECT_EQ(frame.duration, expected.video[index].duration);
    EXPECT_EQ(frame.width, expected.video[index].width);
    EXPECT_EQ(frame.height, expected.video[index].height);
    const PlaneSamples hardware_planes = ReadPlanes(frame);
    const PlaneSamples software_planes = ReadPlanes(expected.video[index]);
    const Difference luma = Compare(hardware_planes.luma, software_planes.luma);
    const Difference chroma =
        Compare(hardware_planes.chroma, software_planes.chroma);
    EXPECT_LE(luma.max, kMaxSampleDifference);
    EXPECT_LE(luma.mean, kMaxMeanDifference);
    EXPECT_LE(chroma.max, kMaxSampleDifference);
    EXPECT_LE(chroma.mean, kMaxMeanDifference);
    worst_luma.max = std::max(worst_luma.max, luma.max);
    worst_luma.mean = std::max(worst_luma.mean, luma.mean);
    worst_chroma.max = std::max(worst_chroma.max, chroma.max);
    worst_chroma.mean = std::max(worst_chroma.mean, chroma.mean);
  }
  RecordProperty("luma_max_difference", worst_luma.max);
  RecordProperty("luma_worst_mean_difference", std::to_string(worst_luma.mean));
  RecordProperty("chroma_max_difference", worst_chroma.max);
  RecordProperty("chroma_worst_mean_difference",
                 std::to_string(worst_chroma.mean));
}

TEST_P(VideoToolboxDecoderTest, MetalReadbackMatchesSoftwareDecode) {
  const Fixture fixture = GetParam();
  const ClipStream stream = Load(fixture.file, StreamType::kVideo);
  const Session software(fixture.software, stream);
  ASSERT_TRUE(software.Status().ok()) << software.Status();
  const DecodeOutput expected = software.Run(stream.samples);
  ASSERT_FALSE(expected.timed_out);
  ASSERT_TRUE(expected.end_of_stream);
  ASSERT_THAT(expected.errors, IsEmpty());
  ASSERT_EQ(expected.video.size(), kFramesPerFixture);

  const DecodedVideoFrame& first = expected.video.front();
  const PixelSize size{.width = first.width, .height = first.height};
  MetalPresenterOptions options;
  options.offscreen_logical_size = size;
  auto presenter = MetalPresenter::Create(options);
  if (!presenter.ok()) {
    if (testing::GpuRequired()) {
      FAIL() << "A Metal device is required: " << presenter.status();
    }
    GTEST_SKIP() << "No Metal device: " << presenter.status();
  }

  const auto before = decode_test::ObservedSessions();
  const Session hardware(fixture.hardware, stream, HardwareOptions(), 1,
                         std::make_shared<VideoToolboxProbe>());
  ASSERT_TRUE(hardware.Status().ok()) << hardware.Status();
  const DecodeOutput actual = hardware.Run(stream.samples);
  const auto after = decode_test::ObservedSessions();
  ASSERT_GT(after.created, before.created);
  ASSERT_EQ(after.hardware - before.hardware, after.created - before.created);
  ASSERT_FALSE(actual.timed_out);
  ASSERT_TRUE(actual.end_of_stream);
  ASSERT_THAT(actual.errors, IsEmpty());
  ASSERT_EQ(actual.video.size(), expected.video.size());

  constexpr int kMaxRgbaDifference = 4;
  constexpr double kMaxMeanRgbaDifference = 1.0;
  Difference worst;
  for (size_t index = 0; index < actual.video.size(); ++index) {
    SCOPED_TRACE(index);
    const DecodedVideoFrame& reference_frame = expected.video[index];
    const DecodedVideoFrame& hardware_frame = actual.video[index];
    ASSERT_EQ(hardware_frame.presentation_time,
              reference_frame.presentation_time);
    ASSERT_EQ(reference_frame.format, fixture.software_format);
    const auto* surface =
        dynamic_cast<const CoreVideoSurface*>(SurfaceOf(hardware_frame));
    ASSERT_NE(surface, nullptr);
    ASSERT_EQ(surface->Layout().format, fixture.hardware_format);
    const void* const io_surface =
        static_cast<const void*>(CVPixelBufferGetIOSurface(
            static_cast<CVPixelBufferRef>(surface->PixelBuffer())));
    ASSERT_NE(io_surface, nullptr);

    PresentRequest request;
    request.frame = &reference_frame;
    const absl::Status reference_status = (*presenter)->Present(request);
    ASSERT_TRUE(reference_status.ok()) << reference_status;
    ASSERT_EQ((*presenter)->BoundPlanes().size(), 3U);
    const auto reference = (*presenter)->ReadbackTarget();
    ASSERT_TRUE(reference.ok()) << reference.status();
    ASSERT_EQ(reference->size, size);

    request.frame = &hardware_frame;
    const absl::Status hardware_status = (*presenter)->Present(request);
    ASSERT_TRUE(hardware_status.ok()) << hardware_status;
    const auto planes = (*presenter)->BoundPlanes();
    ASSERT_EQ(planes.size(), 2U);
    EXPECT_EQ(planes[0].io_surface, io_surface);
    EXPECT_EQ(planes[1].io_surface, io_surface);
    EXPECT_EQ(planes[0].io_surface_plane, 0U);
    EXPECT_EQ(planes[1].io_surface_plane, 1U);
    const auto rendered = (*presenter)->ReadbackTarget();
    ASSERT_TRUE(rendered.ok()) << rendered.status();
    ASSERT_EQ(rendered->size, size);

    const Difference difference = Compare(rendered->pixels, reference->pixels);
    EXPECT_LE(difference.max, kMaxRgbaDifference);
    EXPECT_LE(difference.mean, kMaxMeanRgbaDifference);
    worst.max = std::max(worst.max, difference.max);
    worst.mean = std::max(worst.mean, difference.mean);
  }
  RecordProperty("rgba_max_difference", worst.max);
  RecordProperty("rgba_worst_mean_difference", std::to_string(worst.mean));
}

TEST_P(VideoToolboxDecoderTest, FramesOutliveTheDecoder) {
  const Fixture fixture = GetParam();
  const ClipStream stream = Load(fixture.file, StreamType::kVideo);
  std::vector<DecodedVideoFrame> frames;
  {
    const Session hardware(fixture.hardware, stream, HardwareOptions(), 1,
                           std::make_shared<VideoToolboxProbe>());
    ASSERT_TRUE(hardware.Status().ok()) << hardware.Status();
    frames = hardware.Run(stream.samples).video;
  }
  ASSERT_FALSE(frames.empty());
  for (const DecodedVideoFrame& frame : frames) {
    const PlaneSamples planes = ReadPlanes(frame);
    EXPECT_FALSE(planes.luma.empty());
  }
}

TEST_P(VideoToolboxDecoderTest, FramesTakeTheMappedPathOnAnUploadingPresenter) {
  const Fixture fixture = GetParam();
  const ClipStream stream = Load(fixture.file, StreamType::kVideo);
  const Session hardware(fixture.hardware, stream, HardwareOptions(), 1,
                         std::make_shared<VideoToolboxProbe>());
  ASSERT_TRUE(hardware.Status().ok()) << hardware.Status();
  const DecodeOutput output = hardware.Run(stream.samples);
  ASSERT_FALSE(output.video.empty());
  SurfacePathCounters counters;
  for (const DecodedVideoFrame& frame : output.video) {
    const auto prepared =
        PrepareFrameForPresenter(frame, SdlGpuSurfaceCapabilities());
    ASSERT_TRUE(prepared.ok()) << prepared.status();
    EXPECT_EQ(prepared->path, SurfacePath::kMapped);
    EXPECT_EQ(prepared->frame.format, fixture.hardware_format);
    EXPECT_EQ(prepared->frame.width, frame.width);
    EXPECT_EQ(prepared->frame.height, frame.height);
    EXPECT_NE(prepared->frame.planes[0].data, nullptr);
    EXPECT_NE(prepared->frame.planes[1].data, nullptr);
    ++counters.mapped_frames;
  }
  EXPECT_EQ(counters.mapped_frames, output.video.size());
}

INSTANTIATE_TEST_SUITE_P(Codecs, VideoToolboxDecoderTest,
                         ::testing::ValuesIn(kFixtures),
                         [](const ::testing::TestParamInfo<Fixture>& info) {
                           return std::string(info.param.name);
                         });

TEST(VideoToolboxFailureTest, AFailedFirstFrameIsADecodeErrorWithNoOutput) {
  if (!VideoToolboxProbe().IsHardwareDecodeSupported(CodecId::kH264)) {
    GTEST_SKIP() << "VideoToolbox has no hardware H.264 decoder";
  }
  DesktopDecoderOptions options;
  options.videotoolbox_frame_wrapper =
      [](void*) -> absl::StatusOr<std::shared_ptr<const void>> {
    return absl::InternalError("no surface");
  };
  const ClipStream stream = Load(kFixtures[0].file, StreamType::kVideo);
  const Session hardware("videotoolbox.h264", stream, options, 1,
                         std::make_shared<VideoToolboxProbe>());
  ASSERT_TRUE(hardware.Status().ok()) << hardware.Status();
  const DecodeOutput output = hardware.Run(stream.samples, 1, false);
  EXPECT_TRUE(output.video.empty());
  ASSERT_FALSE(output.errors.empty());
  EXPECT_EQ(output.errors.front().category, PortErrorCategory::kDecode);
}

TEST(VideoToolboxFactoryTest, ListsNoHardwareCandidateWithoutAFrameWrapper) {
  const DesktopComponentFactory factory({},
                                        std::make_shared<VideoToolboxProbe>());
  const auto candidates = factory.GetDecoderCandidates(StreamType::kVideo);
  ASSERT_TRUE(candidates.ok());
  for (const DecoderCandidate& candidate : *candidates) {
    EXPECT_NE(candidate.kind, DecoderKind::kHardware) << candidate.name;
  }
}

TEST(VideoToolboxFactoryTest, ListsHardwareCandidatesFirstForSupportedCodecs) {
  const VideoToolboxProbe probe;
  const DesktopComponentFactory factory(HardwareOptions(),
                                        std::make_shared<VideoToolboxProbe>());
  const auto candidates = factory.GetDecoderCandidates(StreamType::kVideo);
  ASSERT_TRUE(candidates.ok());
  size_t hardware = 0;
  for (const CodecId codec : {CodecId::kH264, CodecId::kHevc, CodecId::kAv1}) {
    if (probe.IsHardwareDecodeSupported(codec)) {
      ++hardware;
    }
  }
  ASSERT_GE(candidates->size(), hardware);
  for (size_t index = 0; index < candidates->size(); ++index) {
    const DecoderCandidate& candidate = (*candidates)[index];
    EXPECT_EQ(candidate.kind == DecoderKind::kHardware, index < hardware)
        << candidate.name;
    if (candidate.kind == DecoderKind::kHardware) {
      EXPECT_EQ(candidate.output, DecoderOutput::kGpuSurface);
      EXPECT_FALSE(candidate.secure);
      EXPECT_EQ(candidate.codecs.size(), 1U);
    }
  }
}

TEST(VideoToolboxFactoryTest, NeverListsHardwareForAudio) {
  const DesktopComponentFactory factory(HardwareOptions(),
                                        std::make_shared<VideoToolboxProbe>());
  const auto candidates = factory.GetDecoderCandidates(StreamType::kAudio);
  ASSERT_TRUE(candidates.ok());
  for (const DecoderCandidate& candidate : *candidates) {
    EXPECT_NE(candidate.kind, DecoderKind::kHardware) << candidate.name;
  }
}

TEST(VideoToolboxFactoryTest, RefusesAHardwareCandidateWithoutAFrameWrapper) {
  const DesktopComponentFactory enabled(HardwareOptions(),
                                        std::make_shared<VideoToolboxProbe>());
  const auto listed = enabled.GetDecoderCandidates(StreamType::kVideo);
  ASSERT_TRUE(listed.ok());
  const auto found =
      std::ranges::find_if(*listed, [](const DecoderCandidate& candidate) {
        return candidate.kind == DecoderKind::kHardware;
      });
  if (found == listed->end()) {
    GTEST_SKIP() << "VideoToolbox has no hardware decoder";
  }
  DesktopComponentFactory disabled({}, std::make_shared<VideoToolboxProbe>());
  const ClipStream stream = Load(kFixtures[0].file, StreamType::kVideo);
  const auto created =
      disabled.CreateDecoder(*found, decode_test::ConfigOf(stream), 1,
                             std::make_shared<decode_test::EventCollector>());
  EXPECT_EQ(created.status().code(), absl::StatusCode::kFailedPrecondition);
}

TEST(VideoToolboxCapabilityTest,
     QueryDecodingMatchesBuildProfileAndHardwareSupport) {
  DecodeLimits limits;
  limits.hardware_decode_offered = true;
  const DesktopCapabilityProvider provider(
      limits, std::make_shared<VideoToolboxProbe>());
  struct Case {
    CodecId codec;
    const char* codec_string;
    CMVideoCodecType type;
  };
  const std::array<Case, 5> cases = {{
      {.codec = CodecId::kH264,
       .codec_string = "avc1.640033",
       .type = kCMVideoCodecType_H264},
      {.codec = CodecId::kHevc,
       .codec_string = "hvc1.1.6.L153.B0",
       .type = kCMVideoCodecType_HEVC},
      {.codec = CodecId::kHevc,
       .codec_string = "hvc1.2.4.L153.B0",
       .type = kCMVideoCodecType_HEVC},
      {.codec = CodecId::kAv1,
       .codec_string = "av01.0.08M.08",
       .type = kCMVideoCodecType_AV1},
      {.codec = CodecId::kAv1,
       .codec_string = "av01.0.08M.10",
       .type = kCMVideoCodecType_AV1},
  }};
  for (const Case& test : cases) {
    SCOPED_TRACE(test.codec_string);
    CapabilityRequest request;
    request.stream.codec = test.codec;
    request.stream.codec_string = test.codec_string;
    VideoInfo video;
    video.coded_width = 3840;
    video.coded_height = 2160;
    video.display_width = 3840;
    video.display_height = 2160;
    video.frame_rate = Rational::Of(120, 1);
    request.stream.format = video;
    request.mime_type = "video/mp4";
    const auto capability = provider.QueryDecoding(request);
    ASSERT_TRUE(capability.ok()) << capability.status();
    constexpr bool kHasVideoToolbox = LUX_FFMPEG_PATENT_DECODERS != 0;
    EXPECT_EQ(capability->supported,
              kHasVideoToolbox || test.codec == CodecId::kAv1);
    const bool hardware =
        kHasVideoToolbox && VTIsHardwareDecodeSupported(test.type) != 0;
    EXPECT_EQ(capability->power_efficient, hardware);
    EXPECT_EQ(capability->smooth, hardware);
  }
}

TEST(VideoToolboxSurfacePathTest, SdlGpuMapsCoreVideoSurfaces) {
  const SurfacePath path = CoreVideoPathFor(SdlGpuSurfaceCapabilities());
  EXPECT_EQ(path, SurfacePath::kMapped);
  EXPECT_FALSE(AllowsHardwareCandidate(HardwarePreference::kAuto, path));
  EXPECT_TRUE(AllowsHardwareCandidate(HardwarePreference::kAlways, path));
  EXPECT_FALSE(AllowsHardwareCandidate(HardwarePreference::kNever, path));
}

}
}
