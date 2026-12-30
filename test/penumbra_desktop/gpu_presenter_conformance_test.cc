#include <SDL3/SDL_events.h>

#include <memory>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gpu_test_environment.h"
#include "gtest/gtest.h"
#include "penumbra/desktop/video/gpu_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/sdl_session.h"
#include "penumbra/desktop/video/window_presenter.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "presenter_conformance.h"

namespace penumbra::desktop::conformance {
namespace {

class GpuHarness final : public PresenterHarness {
 public:
  GpuHarness(std::unique_ptr<SdlVideoSession> session,
             std::unique_ptr<GpuPresenter> presenter)
      : session_(std::move(session)), presenter_(std::move(presenter)) {}

  Presenter& GetPresenter() override { return *presenter_; }

  absl::Status Refresh(const PresentRequest& request) override {
    return presenter_->Present(request);
  }

  void SettleFeedback() override {}

  DecodedVideoFrame MakeCpuFrame(MediaTime presentation_time) override {
    return MakeUniformI420Frame(presentation_time);
  }

 private:
  std::unique_ptr<SdlVideoSession> session_;
  std::unique_ptr<GpuPresenter> presenter_;
};

std::unique_ptr<PresenterHarness> MakeGpuHarness() {
  absl::StatusOr<std::unique_ptr<SdlVideoSession>> session =
      SdlVideoSession::Create(SessionMode::kHeadless);
  if (!session.ok()) {
    if (testing::GpuRequired()) {
      ADD_FAILURE() << "A GPU device is required: " << session.status();
    }
    return nullptr;
  }
  GpuPresenterOptions options;
  options.offscreen_logical_size = PixelSize{.width = 64, .height = 64};
  absl::StatusOr<std::unique_ptr<GpuPresenter>> presenter =
      GpuPresenter::Create(options);
  if (!presenter.ok()) {
    if (testing::GpuRequired()) {
      ADD_FAILURE() << "A GPU device is required: " << presenter.status();
    }
    return nullptr;
  }
  return std::make_unique<GpuHarness>(*std::move(session),
                                      *std::move(presenter));
}

using testing::GpuTest;

TEST_F(GpuTest, FirstOffscreenVideoFrameReusesTheConversionPipeline) {
  auto presenter = CreatePresenter();
  if (presenter == nullptr) {
    return;
  }
  const auto context = presenter->Context();
  const auto initial_pipelines = context->counters.pipelines.load();
  const auto frame = MakeUniformI420Frame(MediaTime::Zero());
  PresentRequest request;
  request.frame = &frame;
  ASSERT_TRUE(presenter->Present(request).ok());
  EXPECT_GT(initial_pipelines, 0);
  EXPECT_EQ(context->counters.pipelines.load(), initial_pipelines);
}

TEST(DisplayStateEventTest, AChangeOfDisplayOrItsModeIsReadAgain) {
  for (const SDL_EventType type :
       {SDL_EVENT_WINDOW_DISPLAY_CHANGED, SDL_EVENT_WINDOW_HDR_STATE_CHANGED,
        SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED}) {
    SDL_Event event{};
    event.type = type;
    EXPECT_TRUE(IsDisplayStateEvent(event)) << type;
  }
  SDL_Event unrelated{};
  unrelated.type = SDL_EVENT_MOUSE_MOTION;
  EXPECT_FALSE(IsDisplayStateEvent(unrelated));
}

INSTANTIATE_TEST_SUITE_P(SdlGpu, PresenterConformanceTest,
                         ::testing::Values(PresenterCase{
                             .name = "Offscreen", .make = MakeGpuHarness}),
                         PresenterCaseName);

}
}
