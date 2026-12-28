#include <CoreVideo/CVPixelBuffer.h>
#include <CoreVideo/CVPixelBufferIOSurface.h>
#include <IOSurface/IOSurfaceRef.h>
#include <IOSurface/IOSurfaceTypes.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_version.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "gpu_test_environment.h"
#include "gtest/gtest.h"
#include "penumbra/desktop/decode_session.h"
#include "penumbra/desktop/decode_test_util.h"
#include "penumbra/desktop/desktop_component_factory.h"
#include "penumbra/desktop/video/core_video_surface.h"
#include "penumbra/desktop/video/gpu_presenter.h"
#include "penumbra/desktop/video/metal_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/sdl_session.h"
#include "penumbra/desktop/video/surface_path.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/desktop/video/videotoolbox_support.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/stream_info.h"
#include "test/penumbra_desktop/videotoolbox_session_observer.h"

namespace penumbra::desktop {
namespace {

using decode_test::ClipStream;
using decode_test::DecodeOutput;
using decode_test::Load;
using decode_test::Session;

struct DeviceProperty {
  std::string name;
  SDL_PropertyType type = SDL_PROPERTY_TYPE_INVALID;
};

void CollectProperty(void* userdata, SDL_PropertiesID properties,
                     const char* name) {
  auto* collected = static_cast<std::vector<DeviceProperty>*>(userdata);
  collected->push_back(
      {.name = name, .type = SDL_GetPropertyType(properties, name)});
}

uint64_t Median(std::vector<uint64_t> values) {
  if (values.empty()) {
    return 0;
  }
  const auto middle =
      values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
  std::ranges::nth_element(values, middle);
  return *middle;
}

class SdlGpuInteropProbeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    auto session = SdlVideoSession::Create(SessionMode::kHeadless);
    if (!session.ok()) {
      Unavailable(session.status());
      return;
    }
    session_ = *std::move(session);
  }

  static void Unavailable(const absl::Status& status) {
    if (testing::GpuRequired()) {
      FAIL() << "A GPU device is required: " << status;
    }
    GTEST_SKIP() << "No GPU device: " << status;
  }

  std::unique_ptr<SdlVideoSession> session_;
};

TEST_F(SdlGpuInteropProbeTest, SdlGpuDeviceExposesNoNativeObjects) {
  const std::unique_ptr<SDL_GPUDevice, decltype(&SDL_DestroyGPUDevice)> device(
      SDL_CreateGPUDevice(
          SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_METALLIB, false,
          nullptr),
      SDL_DestroyGPUDevice);
  if (device == nullptr) {
    Unavailable(absl::UnavailableError(SDL_GetError()));
    return;
  }
  const char* const driver = SDL_GetGPUDeviceDriver(device.get());
  ASSERT_NE(driver, nullptr);
  std::vector<DeviceProperty> properties;
  ASSERT_TRUE(SDL_EnumerateProperties(SDL_GetGPUDeviceProperties(device.get()),
                                      CollectProperty, &properties));

  EXPECT_STREQ(driver, "metal");
  std::vector<std::string> names;
  names.reserve(properties.size());
  for (const DeviceProperty& property : properties) {
    names.push_back(property.name);
    EXPECT_EQ(property.type, SDL_PROPERTY_TYPE_STRING)
        << property.name
        << " is not a string: SDL_GPU may now expose a native object, so "
           "ADR-0050's import decision should be revisited";
  }
  EXPECT_NE(std::ranges::find(names, SDL_PROP_GPU_DEVICE_NAME_STRING),
            names.end());
  RecordProperty("sdl_version",
                 absl::StrCat(SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), ".",
                              SDL_VERSIONNUM_MINOR(SDL_GetVersion()), ".",
                              SDL_VERSIONNUM_MICRO(SDL_GetVersion())));
  RecordProperty("gpu_driver", driver);
  RecordProperty("device_properties", absl::StrJoin(names, ","));
}

TEST_F(SdlGpuInteropProbeTest,
       DecodedSurfaceIsImportedByMetalAndCopiedForSdlGpu) {
  if (!VideoToolboxProbe().IsHardwareDecodeSupported(CodecId::kH264)) {
    GTEST_SKIP() << "VideoToolbox has no hardware H.264 decoder";
  }
  const char* fixture = SDL_getenv("LUX_DECODE_SPIKE_FIXTURE");
  const ClipStream stream =
      Load(fixture != nullptr ? fixture : "h264_high_bframes.mp4",
           StreamType::kVideo);
  ASSERT_FALSE(stream.samples.empty());
  ASSERT_EQ(stream.info.codec, CodecId::kH264);

  DesktopDecoderOptions options;
  options.videotoolbox_frame_wrapper = CoreVideoFrameWrapper();
  const auto before = decode_test::ObservedSessions();
  DecodeOutput decoded;
  {
    const Session hardware("videotoolbox.h264", stream, options, 1,
                           std::make_shared<VideoToolboxProbe>());
    ASSERT_TRUE(hardware.Status().ok()) << hardware.Status();
    decoded = hardware.Run(stream.samples);
  }
  const auto after = decode_test::ObservedSessions();
  ASSERT_GT(after.created, before.created);
  ASSERT_EQ(after.hardware - before.hardware, after.created - before.created);
  ASSERT_FALSE(decoded.timed_out);
  ASSERT_FALSE(decoded.video.empty());

  const DecodedVideoFrame& first = decoded.video.front();
  const PixelSize size{.width = first.width, .height = first.height};
  MetalPresenterOptions metal_options;
  metal_options.offscreen_logical_size = size;
  auto metal = MetalPresenter::Create(metal_options);
  if (!metal.ok()) {
    Unavailable(metal.status());
    return;
  }
  GpuPresenterOptions gpu_options;
  gpu_options.offscreen_logical_size = size;
  auto sdl_gpu = GpuPresenter::Create(gpu_options);
  if (!sdl_gpu.ok()) {
    Unavailable(sdl_gpu.status());
    return;
  }

  std::vector<uint64_t> imported_ns;
  std::vector<uint64_t> mapped_ns;
  std::set<IOSurfaceID> surface_ids;
  for (const DecodedVideoFrame& frame : decoded.video) {
    SCOPED_TRACE(frame.presentation_time.InMicroseconds());
    ASSERT_EQ(frame.format, PixelFormat::kOpaque);
    const auto* surface =
        dynamic_cast<const CoreVideoSurface*>(SurfaceOf(frame));
    ASSERT_NE(surface, nullptr);
    auto* const io_surface = CVPixelBufferGetIOSurface(
        static_cast<CVPixelBufferRef>(surface->PixelBuffer()));
    ASSERT_NE(io_surface, nullptr);
    surface_ids.insert(IOSurfaceGetID(io_surface));

    const uint64_t import_start = SDL_GetTicksNS();
    const auto imported =
        PrepareFrameForPresenter(frame, (*metal)->Capabilities());
    ASSERT_TRUE(imported.ok()) << imported.status();
    ASSERT_EQ(imported->path, SurfacePath::kImported);
    PresentRequest request;
    request.frame = &imported->frame;
    const absl::Status metal_status = (*metal)->Present(request);
    imported_ns.push_back(SDL_GetTicksNS() - import_start);
    ASSERT_TRUE(metal_status.ok()) << metal_status;
    const auto planes = (*metal)->BoundPlanes();
    ASSERT_EQ(planes.size(), 2U);
    for (uint32_t plane = 0; plane < planes.size(); ++plane) {
      ASSERT_EQ(planes[plane].io_surface, static_cast<const void*>(io_surface));
      EXPECT_EQ(planes[plane].io_surface_plane, plane);
      EXPECT_EQ(
          planes[plane].width,
          static_cast<int32_t>(IOSurfaceGetWidthOfPlane(io_surface, plane)));
      EXPECT_EQ(
          planes[plane].height,
          static_cast<int32_t>(IOSurfaceGetHeightOfPlane(io_surface, plane)));
    }

    const uint64_t map_start = SDL_GetTicksNS();
    const auto mapped =
        PrepareFrameForPresenter(frame, (*sdl_gpu)->Capabilities());
    ASSERT_TRUE(mapped.ok()) << mapped.status();
    ASSERT_EQ(mapped->path, SurfacePath::kMapped);
    ASSERT_EQ(mapped->frame.format, surface->Layout().format);
    request.frame = &mapped->frame;
    const absl::Status gpu_status = (*sdl_gpu)->Present(request);
    mapped_ns.push_back(SDL_GetTicksNS() - map_start);
    ASSERT_TRUE(gpu_status.ok()) << gpu_status;
  }
  (*metal)->WaitIdle();

  constexpr uint64_t kNsPerUs = 1000;
  RecordProperty("frame_size", absl::StrCat(size.width, "x", size.height));
  RecordProperty("frames", std::to_string(decoded.video.size()));
  RecordProperty("distinct_surfaces", std::to_string(surface_ids.size()));
  RecordProperty("median_metal_import_us",
                 std::to_string(Median(imported_ns) / kNsPerUs));
  RecordProperty("median_sdl_gpu_mapped_us",
                 std::to_string(Median(mapped_ns) / kNsPerUs));
}

}
}
