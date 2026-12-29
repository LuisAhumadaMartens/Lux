#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "lux/cli/args.h"
#include "penumbra/desktop/desktop_port.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "video_digest_capture.h"

namespace lux::cli {
namespace {

struct Picture {
  std::shared_ptr<std::vector<std::uint8_t>> luma;
  std::shared_ptr<std::vector<std::uint8_t>> blue;
  std::shared_ptr<std::vector<std::uint8_t>> red;
  penumbra::DecodedVideoFrame frame;
};

std::shared_ptr<std::vector<std::uint8_t>> Plane(std::size_t width,
                                                 std::size_t height,
                                                 std::size_t stride,
                                                 std::uint8_t first,
                                                 std::uint8_t padding) {
  auto bytes =
      std::make_shared<std::vector<std::uint8_t>>(stride * height, padding);
  std::uint8_t value = first;
  for (std::size_t row = 0; row < height; ++row) {
    for (std::size_t column = 0; column < width; ++column) {
      bytes->at((row * stride) + column) = value;
      ++value;
    }
  }
  return bytes;
}

Picture FourByTwo(std::size_t padding_bytes, std::uint8_t padding,
                  std::int64_t time_us = 0) {
  Picture picture;
  picture.luma = Plane(4, 2, 4 + padding_bytes, 1, padding);
  picture.blue = Plane(2, 1, 2 + padding_bytes, 100, padding);
  picture.red = Plane(2, 1, 2 + padding_bytes, 200, padding);
  picture.frame.presentation_time =
      penumbra::MediaTime::FromMicroseconds(time_us);
  picture.frame.width = 4;
  picture.frame.height = 2;
  picture.frame.format = penumbra::PixelFormat::kI420;
  picture.frame.planes[0] = {
      .data = picture.luma->data(),
      .stride = static_cast<std::int32_t>(4 + padding_bytes)};
  picture.frame.planes[1] = {
      .data = picture.blue->data(),
      .stride = static_cast<std::int32_t>(2 + padding_bytes)};
  picture.frame.planes[2] = {
      .data = picture.red->data(),
      .stride = static_cast<std::int32_t>(2 + padding_bytes)};
  return picture;
}

class VideoDigestCaptureTest : public testing::Test {
 protected:
  void SetUp() override {
    previous_ = std::filesystem::current_path();
    static std::atomic<unsigned> counter{0};
    const auto time =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory = std::filesystem::temp_directory_path() /
                           ("lux-video-digests-" + std::to_string(time) + "-" +
                            std::to_string(counter++));
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    directory_ = directory;
    std::filesystem::current_path(directory_);
  }

  void TearDown() override {
    std::filesystem::current_path(previous_);
    if (!directory_.empty()) {
      std::filesystem::remove_all(directory_);
    }
  }

  static std::string Read(const std::string& name) {
    std::ifstream file(name);
    return {std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()};
  }

 private:
  std::filesystem::path previous_;
  std::filesystem::path directory_;
};

TEST_F(VideoDigestCaptureTest, DigestsTheVisiblePictureOnly) {
  const Picture tight = FourByTwo(0, 0);
  const Picture padded = FourByTwo(3, 0xAB);
  const std::optional<std::string> digest =
      VideoDigestCapture::Digest(tight.frame);
  ASSERT_TRUE(digest.has_value());
  EXPECT_EQ(digest->size(), 64U);
  EXPECT_EQ(VideoDigestCapture::Digest(padded.frame), digest);

  const Picture changed = FourByTwo(0, 0);
  changed.red->at(1) = 77;
  EXPECT_NE(VideoDigestCapture::Digest(changed.frame), digest);
}

TEST_F(VideoDigestCaptureTest, DigestIsTheSha256OfThePlanesInOrder) {
  Picture picture = FourByTwo(0, 0);
  picture.frame.width = 2;
  picture.frame.height = 2;
  picture.luma->assign({1, 2, 0, 0, 3, 4, 0, 0});
  picture.blue->assign({5, 0});
  picture.red->assign({6, 0});
  EXPECT_EQ(VideoDigestCapture::Digest(picture.frame),
            "7192385c3c0605de55bb9476ce1d90748190ecb32a8eed7f5207b30cf6a1fe89");
}

TEST_F(VideoDigestCaptureTest, AFrameWithoutReadablePlanesHasNoDigest) {
  Picture opaque = FourByTwo(0, 0);
  opaque.frame.format = penumbra::PixelFormat::kOpaque;
  EXPECT_FALSE(VideoDigestCapture::Digest(opaque.frame).has_value());

  Picture missing = FourByTwo(0, 0);
  missing.frame.planes[2].data = nullptr;
  EXPECT_FALSE(VideoDigestCapture::Digest(missing.frame).has_value());

  Picture narrow = FourByTwo(0, 0);
  narrow.frame.planes[0].stride = 3;
  EXPECT_FALSE(VideoDigestCapture::Digest(narrow.frame).has_value());
}

TEST_F(VideoDigestCaptureTest, WritesOneLinePerFrameThroughThePortOption) {
  VideoDigestCapture capture;
  ASSERT_TRUE(capture.Open(std::string("digests.txt")));
  ASSERT_TRUE(capture.IsOpen());
  penumbra::desktop::DesktopPortOptions desktop;
  capture.Attach(desktop);
  ASSERT_TRUE(static_cast<bool>(desktop.decoded_video_capture));

  const Picture first = FourByTwo(0, 0, 0);
  const Picture second = FourByTwo(2, 9, 41'667);
  desktop.decoded_video_capture(first.frame);
  desktop.decoded_video_capture(second.frame);

  ASSERT_TRUE(capture.Finish());
  const std::string digest = *VideoDigestCapture::Digest(first.frame);
  EXPECT_EQ(Read("digests.txt"),
            "0 4x2 " + digest + "\n41667 4x2 " + digest + "\n");
}

TEST_F(VideoDigestCaptureTest, AnUnreadableFrameFailsTheCapture) {
  VideoDigestCapture capture;
  ASSERT_TRUE(capture.Open(std::string("digests.txt")));
  Picture opaque = FourByTwo(0, 0);
  opaque.frame.format = penumbra::PixelFormat::kOpaque;
  capture.Record(FourByTwo(0, 0).frame);
  capture.Record(opaque.frame);
  EXPECT_FALSE(capture.Finish());
}

TEST_F(VideoDigestCaptureTest, AFrameWithoutATimeFailsTheCapture) {
  VideoDigestCapture capture;
  ASSERT_TRUE(capture.Open(std::string("digests.txt")));
  Picture untimed = FourByTwo(0, 0);
  untimed.frame.presentation_time = penumbra::MediaTime::Unknown();
  capture.Record(untimed.frame);
  EXPECT_FALSE(capture.Finish());
}

TEST_F(VideoDigestCaptureTest, WithoutAPathItStaysClosedAndAttachesNothing) {
  VideoDigestCapture capture;
  ASSERT_TRUE(capture.Open(std::nullopt));
  EXPECT_FALSE(capture.IsOpen());
  penumbra::desktop::DesktopPortOptions desktop;
  capture.Attach(desktop);
  EXPECT_FALSE(static_cast<bool>(desktop.decoded_video_capture));
  EXPECT_TRUE(capture.Finish());
}

TEST_F(VideoDigestCaptureTest, ChecksItsPathAgainstTheOtherOutputs) {
  Options options;
  options.evidence_path = "digests.txt";
  options.pcm_capture_path = "audio.f32le";
  EXPECT_EQ(VideoDigestCapture::CheckPaths(options, ""), "");
  options.video_digest_capture_path = "digests.txt";
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
  options.evidence_path = "log.jsonl";
  EXPECT_EQ(VideoDigestCapture::CheckPaths(options, ""), "");
  options.pcm_capture_path = "digests.txt";
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
  options.video_digest_capture_path = "nested/digests.txt";
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
  options.video_digest_capture_path = "..";
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
}

TEST_F(VideoDigestCaptureTest, RejectsAliasesOfAnOutputBeforeItExists) {
  Options options;
  options.video_digest_capture_path = "digests.txt";
  options.evidence_path = "./digests.txt";
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
  options.evidence_path = std::filesystem::absolute("digests.txt").string();
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
  EXPECT_FALSE(std::filesystem::exists("digests.txt"));
}

TEST_F(VideoDigestCaptureTest, RejectsAliasesOfTheInputFiles) {
  std::ofstream("input clip.mp4") << "media";
  std::filesystem::create_hard_link("input clip.mp4", "digests.txt");
  const std::string source_url =
      "file://" + std::filesystem::current_path().generic_string() +
      "/input%20clip.mp4";
  Options options;
  options.video_digest_capture_path = "digests.txt";
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, source_url), "");
  options.scenario_path = "input clip.mp4";
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
  options.ca_bundle_path = options.scenario_path;
  options.scenario_path.reset();
  EXPECT_NE(VideoDigestCapture::CheckPaths(options, ""), "");
  EXPECT_EQ(Read("input clip.mp4"), "media");
}

}
}
