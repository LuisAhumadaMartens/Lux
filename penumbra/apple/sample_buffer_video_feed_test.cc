#include "penumbra/apple/sample_buffer_video_feed.h"

#include <CoreFoundation/CFArray.h>
#include <CoreFoundation/CFBase.h>
#include <CoreFoundation/CFDictionary.h>
#include <CoreFoundation/CFNumber.h>
#include <CoreMedia/CMBlockBuffer.h>
#include <CoreMedia/CMSampleBuffer.h>
#include <CoreMedia/CMTime.h>
#include <MacTypes.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <random>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/apple/core_media_convert.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

constexpr int32_t kTimescale = 1000;

SampleBuffer MakeSample(int64_t pts_ms, int64_t duration_ms, bool key_frame,
                        size_t bytes = 16) {
  CMBlockBufferRef block = nullptr;
  EXPECT_EQ(CMBlockBufferCreateWithMemoryBlock(
                kCFAllocatorDefault, nullptr, bytes, kCFAllocatorDefault,
                nullptr, 0, bytes, kCMBlockBufferAssureMemoryNowFlag, &block),
            kCMBlockBufferNoErr);
  const CoreFoundationOwned<CMBlockBufferRef> owned_block(block);
  const CMSampleTimingInfo timing = {
      .duration = CMTimeMake(duration_ms, kTimescale),
      .presentationTimeStamp = CMTimeMake(pts_ms, kTimescale),
      .decodeTimeStamp = CMTimeMake(pts_ms, kTimescale),
  };
  CMSampleBufferRef buffer = nullptr;
  EXPECT_EQ(
      CMSampleBufferCreate(kCFAllocatorDefault, block, true, nullptr, nullptr,
                           nullptr, 1, 1, &timing, 1, &bytes, &buffer),
      noErr);
  SampleBuffer sample(buffer);
  CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(buffer, 1);
  auto* entry = std::bit_cast<CFMutableDictionaryRef>(
      std::bit_cast<uintptr_t>(CFArrayGetValueAtIndex(attachments, 0)));
  if (!key_frame) {
    CFDictionarySetValue(entry, kCMSampleAttachmentKey_NotSync, kCFBooleanTrue);
  }
  return sample;
}

bool DoNotDisplay(CMSampleBufferRef buffer) {
  CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(buffer, 0);
  if (attachments == nullptr || CFArrayGetCount(attachments) == 0) {
    return false;
  }
  const auto* entry =
      static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0));
  return CFDictionaryGetValue(entry, kCMSampleAttachmentKey_DoNotDisplay) ==
         kCFBooleanTrue;
}

int64_t PtsMs(CMSampleBufferRef buffer) {
  const CMTime pts = CMSampleBufferGetOutputPresentationTimeStamp(buffer);
  return pts.value * 1000 / pts.timescale;
}

class FakeRenderer final : public SampleBufferVideoRenderer {
 public:
  void SetRotation(VideoRotation rotation) override {
    rotations.push_back(rotation);
  }
  void Enqueue(CMSampleBufferRef buffer) override {
    CFRetain(buffer);
    enqueued.emplace_back(buffer);
    if (capacity > 0) {
      --capacity;
    }
  }
  [[nodiscard]] bool ReadyForMoreMediaData() const override {
    return capacity != 0;
  }
  [[nodiscard]] absl::Status Status() const override { return status; }
  [[nodiscard]] bool RequiresFlushToResumeDecoding() const override {
    return requires_flush;
  }
  [[nodiscard]] bool CanResumeDecoding() const override { return can_resume; }
  void Flush() override {
    ++flushes;
    enqueued.clear();
    requires_flush = false;
    status = absl::OkStatus();
  }

  void LoseDecoderInTheBackground() {
    requires_flush = true;
    can_resume = false;
    status = absl::InternalError("interrupted");
  }

  std::vector<SampleBuffer> enqueued;
  std::vector<VideoRotation> rotations;
  int64_t capacity = -1;
  bool requires_flush = false;
  bool can_resume = true;
  absl::Status status;
  int flushes = 0;
};

std::vector<int64_t> PtsOf(const FakeRenderer& renderer) {
  std::vector<int64_t> values;
  values.reserve(renderer.enqueued.size());
  for (const SampleBuffer& buffer : renderer.enqueued) {
    values.push_back(PtsMs(buffer.get()));
  }
  return values;
}

TEST(SampleBufferVideoFeedTest, RefusesADeltaFrameBeforeTheFirstKeyFrame) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  EXPECT_TRUE(feed.NeedsKeyFrame());
  const SampleBuffer delta = MakeSample(0, 40, false);
  EXPECT_EQ(feed.Enqueue(feed.Ticket(), delta.get(), MediaTime::Zero()).code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(renderer.enqueued.empty());
  const SampleBuffer key = MakeSample(0, 40, true);
  EXPECT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).ok());
  EXPECT_FALSE(feed.NeedsKeyFrame());
  EXPECT_TRUE(feed.Enqueue(feed.Ticket(), delta.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(feed.Stats().enqueued, 2U);
}

TEST(SampleBufferVideoFeedTest,
     RotationFollowsPresentationOrderAcrossRecoveryAndSeek) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const MediaTime zero = MediaTime::Zero();
  const MediaTime change = MediaTime::FromMicroseconds(40'000);
  const SampleBuffer initial = MakeSample(0, 40, true);
  const SampleBuffer future = MakeSample(80, 40, true);
  const SampleBuffer earlier = MakeSample(40, 40, false);
  ASSERT_TRUE(
      feed.Enqueue(feed.Ticket(), initial.get(), zero, VideoRotation::k90)
          .ok());
  ASSERT_TRUE(
      feed.Enqueue(feed.Ticket(), future.get(), zero, VideoRotation::k180)
          .ok());
  ASSERT_TRUE(
      feed.Enqueue(feed.Ticket(), earlier.get(), zero, VideoRotation::k180)
          .ok());
  EXPECT_EQ(renderer.rotations, (std::vector{VideoRotation::k90}));
  EXPECT_EQ(feed.NextRotationTime(), change);

  renderer.LoseDecoderInTheBackground();
  renderer.can_resume = true;
  ASSERT_TRUE(feed.Pump(change).ok());
  EXPECT_EQ(renderer.rotations,
            (std::vector{VideoRotation::k90, VideoRotation::k180}));

  const SampleBuffer pending = MakeSample(120, 40, true);
  ASSERT_TRUE(
      feed.Enqueue(feed.Ticket(), pending.get(), change, VideoRotation::k270)
          .ok());
  EXPECT_TRUE(feed.NextRotationTime().is_finite());
  const uint64_t ticket = feed.Flush();
  EXPECT_FALSE(feed.NextRotationTime().is_finite());
  const SampleBuffer preroll = MakeSample(0, 40, true);
  const SampleBuffer target = MakeSample(40, 40, false);
  ASSERT_TRUE(
      feed.Enqueue(ticket, preroll.get(), change, VideoRotation::k90).ok());
  ASSERT_TRUE(DoNotDisplay(preroll.get()));
  ASSERT_TRUE(
      feed.Enqueue(ticket, target.get(), change, VideoRotation::kNone).ok());
  EXPECT_EQ(renderer.rotations,
            (std::vector{VideoRotation::k90, VideoRotation::k180,
                         VideoRotation::kNone}));
}

TEST(SampleBufferVideoFeedTest, FlushInvalidatesEarlierTickets) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const uint64_t first = feed.Ticket();
  const SampleBuffer key = MakeSample(0, 40, true);
  ASSERT_TRUE(feed.Enqueue(first, key.get(), MediaTime::Zero()).ok());
  const uint64_t second = feed.Flush();
  EXPECT_NE(first, second);
  EXPECT_EQ(renderer.flushes, 1);
  EXPECT_TRUE(renderer.enqueued.empty());
  EXPECT_EQ(feed.Enqueue(first, key.get(), MediaTime::Zero()).code(),
            absl::StatusCode::kAborted);
  EXPECT_EQ(feed.Stats().stale, 1U);
  EXPECT_TRUE(renderer.enqueued.empty());
  EXPECT_TRUE(feed.NeedsKeyFrame());
  EXPECT_TRUE(feed.Enqueue(second, key.get(), MediaTime::Zero()).ok());
}

TEST(SampleBufferVideoFeedTest, RejectsMissingBuffers) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  EXPECT_EQ(feed.Enqueue(feed.Ticket(), nullptr, MediaTime::Zero()).code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(SampleBufferVideoFeedTest, AppliesBackpressureUntilTheRendererIsReady) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  const SampleBuffer next = MakeSample(40, 40, false);
  renderer.capacity = 1;
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(feed.Enqueue(feed.Ticket(), next.get(), MediaTime::Zero()).code(),
            absl::StatusCode::kResourceExhausted);
  EXPECT_EQ(renderer.enqueued.size(), 1U);
  EXPECT_EQ(feed.Stats().enqueued, 1U);
  renderer.capacity = 1;
  EXPECT_TRUE(feed.Enqueue(feed.Ticket(), next.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40}));
}

TEST(SampleBufferVideoFeedTest, SurfacesARendererFailure) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  renderer.status = absl::DataLossError("decode failed");
  const SampleBuffer key = MakeSample(0, 40, true);
  EXPECT_EQ(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).code(),
            absl::StatusCode::kDataLoss);
  EXPECT_TRUE(renderer.enqueued.empty());
  const uint64_t ticket = feed.Flush();
  EXPECT_TRUE(feed.Enqueue(ticket, key.get(), MediaTime::Zero()).ok());
}

TEST(SampleBufferVideoFeedTest, MarksSamplesBehindThePlayheadDoNotDisplay) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  const SampleBuffer late = MakeSample(40, 40, false);
  const SampleBuffer current = MakeSample(80, 40, false);
  const MediaTime now = MediaTime::FromMilliseconds(100);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), now).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), late.get(), now).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), current.get(), now).ok());
  EXPECT_TRUE(DoNotDisplay(key.get()));
  EXPECT_TRUE(DoNotDisplay(late.get()));
  EXPECT_FALSE(DoNotDisplay(current.get()));
  EXPECT_EQ(feed.Stats().late, 2U);
}

TEST(SampleBufferVideoFeedTest, UnknownPlayheadMarksNothing) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  ASSERT_TRUE(
      feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Unknown()).ok());
  EXPECT_FALSE(DoNotDisplay(key.get()));
  EXPECT_EQ(feed.Stats().late, 0U);
}

TEST(SampleBufferVideoFeedTest, AFailureThatOnlyNeedsAFlushIsNotReported) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  const SampleBuffer delta = MakeSample(40, 40, false);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).ok());
  renderer.requires_flush = true;
  renderer.status = absl::InternalError("interrupted");
  EXPECT_TRUE(feed.Status().ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), delta.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(renderer.flushes, 1);
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40}));
  renderer.status = absl::InternalError("broken");
  EXPECT_EQ(feed.Status().code(), absl::StatusCode::kInternal);
}

bool EnqueueAll(SampleBufferVideoFeed& feed,
                std::initializer_list<const SampleBuffer*> samples,
                MediaTime now) {
  return std::ranges::all_of(samples, [&](const SampleBuffer* sample) {
    return feed.Enqueue(feed.Ticket(), sample->get(), now).ok();
  });
}

TEST(SampleBufferVideoFeedTest, HoldsSamplesWhileDecodingCannotResume) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  const SampleBuffer delta = MakeSample(40, 40, false);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).ok());
  renderer.LoseDecoderInTheBackground();
  renderer.capacity = 0;
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), delta.get(), MediaTime::Zero()).ok());
  EXPECT_TRUE(feed.Pump(MediaTime::Zero()).ok());
  EXPECT_TRUE(feed.Suspended() && feed.Recovering());
  EXPECT_EQ(renderer.flushes, 0);
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0}));
  EXPECT_EQ(feed.Stats().enqueued, 1U);
}

TEST(SampleBufferVideoFeedTest, ReplaysHeldSamplesOnceDecodingCanResume) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  const SampleBuffer d1 = MakeSample(40, 40, false);
  const SampleBuffer d2 = MakeSample(80, 40, false);
  ASSERT_TRUE(EnqueueAll(feed, {&key}, MediaTime::Zero()));
  renderer.LoseDecoderInTheBackground();
  ASSERT_TRUE(EnqueueAll(feed, {&d1, &d2}, MediaTime::Zero()));

  renderer.can_resume = true;
  ASSERT_TRUE(feed.Pump(MediaTime::FromMilliseconds(90)).ok());
  EXPECT_EQ(renderer.flushes, 1);
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40, 80}));
  EXPECT_TRUE(DoNotDisplay(d1.get()));
  EXPECT_FALSE(DoNotDisplay(d2.get()));
  EXPECT_EQ(feed.Stats().enqueued, 3U);
  EXPECT_EQ(feed.Stats().refed, 1U);
  EXPECT_EQ(feed.Stats().late, 0U);
}

TEST(SampleBufferVideoFeedTest, AKeyFramePassedWhileHeldRetiresTheOlderGroup) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key_a = MakeSample(0, 40, true, 100);
  const SampleBuffer delta_a = MakeSample(40, 40, false, 50);
  const SampleBuffer key_b = MakeSample(80, 40, true, 70);
  const SampleBuffer delta_b = MakeSample(120, 40, false, 50);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key_a.get(), MediaTime::Zero()).ok());
  renderer.requires_flush = true;
  renderer.can_resume = false;
  ASSERT_TRUE(
      EnqueueAll(feed, {&delta_a, &key_b, &delta_b}, MediaTime::Zero()));
  EXPECT_EQ(feed.JournalSize(), 4U);

  renderer.can_resume = true;
  ASSERT_TRUE(feed.Pump(MediaTime::FromMilliseconds(100)).ok());
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{80, 120}));
  EXPECT_EQ(feed.JournalBytes(), 120U);
}

TEST(SampleBufferVideoFeedTest, RefeedsFromTheGroupUnderThePlayhead) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key_a = MakeSample(0, 40, true);
  const SampleBuffer delta_a = MakeSample(40, 40, false);
  const SampleBuffer key_b = MakeSample(80, 40, true);
  const MediaTime now = MediaTime::FromMilliseconds(50);
  ASSERT_TRUE(EnqueueAll(feed, {&key_a, &delta_a, &key_b}, now));
  renderer.requires_flush = true;
  ASSERT_TRUE(feed.Pump(now).ok());
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40, 80}));
  EXPECT_FALSE(DoNotDisplay(delta_a.get()));
  EXPECT_EQ(feed.Stats().refed, 3U);
}

TEST(SampleBufferVideoFeedTest, TheJournalBudgetRetiresTheOldestGroupFirst) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(
      renderer, SampleBufferVideoFeedConfig{.max_recovery_bytes = 100});
  const SampleBuffer key_a = MakeSample(0, 40, true, 40);
  const SampleBuffer delta_a = MakeSample(40, 40, false, 20);
  const SampleBuffer key_b = MakeSample(80, 40, true, 30);
  const SampleBuffer delta_b = MakeSample(120, 40, false, 30);
  ASSERT_TRUE(EnqueueAll(feed, {&key_a, &delta_a, &key_b, &delta_b},
                         MediaTime::Zero()));
  EXPECT_EQ(feed.JournalSize(), 2U);
  EXPECT_EQ(feed.JournalBytes(), 60U);
  renderer.requires_flush = true;
  ASSERT_TRUE(feed.Pump(MediaTime::Zero()).ok());
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{80, 120}));
  EXPECT_EQ(feed.Stats().unrecoverable, 0U);
}

TEST(SampleBufferVideoFeedTest,
     AJournalKeepsEveryGroupThePlayheadHasNotPassed) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key_a = MakeSample(0, 40, true, 100);
  const SampleBuffer delta = MakeSample(40, 40, false, 50);
  const SampleBuffer key_b = MakeSample(80, 40, true, 70);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key_a.get(), MediaTime::Zero()).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), delta.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(feed.JournalSize(), 2U);
  EXPECT_EQ(feed.JournalBytes(), 150U);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key_b.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(feed.JournalSize(), 3U);
  EXPECT_EQ(feed.JournalBytes(), 220U);
  ASSERT_TRUE(feed.Pump(MediaTime::FromMilliseconds(80)).ok());
  EXPECT_EQ(feed.JournalSize(), 1U);
  EXPECT_EQ(feed.JournalBytes(), 70U);
}

TEST(SampleBufferVideoFeedTest,
     RecoversFromASessionInvalidationByRefeedingFromTheKeyFrame) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  const SampleBuffer d1 = MakeSample(40, 40, false);
  const SampleBuffer d2 = MakeSample(80, 40, false);
  const SampleBuffer d3 = MakeSample(120, 40, false);
  const MediaTime now = MediaTime::FromMilliseconds(100);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), now).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), d1.get(), now).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), d2.get(), now).ok());
  renderer.requires_flush = true;
  const uint64_t ticket = feed.Ticket();
  ASSERT_TRUE(feed.Enqueue(ticket, d3.get(), now).ok());
  EXPECT_EQ(renderer.flushes, 1);
  EXPECT_EQ(feed.Ticket(), ticket);
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40, 80, 120}));
  EXPECT_EQ(feed.Stats().recoveries, 1U);
  EXPECT_EQ(feed.Stats().refed, 3U);
  EXPECT_FALSE(feed.Recovering());
  EXPECT_TRUE(DoNotDisplay(key.get()));
  EXPECT_TRUE(DoNotDisplay(d1.get()));
  EXPECT_FALSE(DoNotDisplay(d2.get()));
}

TEST(SampleBufferVideoFeedTest, ResumesARefeedAcrossBackpressure) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  const SampleBuffer key = MakeSample(0, 40, true);
  const SampleBuffer d1 = MakeSample(40, 40, false);
  const SampleBuffer d2 = MakeSample(80, 40, false);
  const SampleBuffer d3 = MakeSample(120, 40, false);
  const MediaTime now = MediaTime::Zero();
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), now).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), d1.get(), now).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), d2.get(), now).ok());
  renderer.requires_flush = true;
  renderer.capacity = 2;
  EXPECT_EQ(feed.Enqueue(feed.Ticket(), d3.get(), now).code(),
            absl::StatusCode::kResourceExhausted);
  EXPECT_TRUE(feed.Recovering());
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40}));
  renderer.capacity = -1;
  EXPECT_TRUE(feed.Pump(now).ok());
  EXPECT_FALSE(feed.Recovering());
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40, 80}));
  EXPECT_TRUE(feed.Enqueue(feed.Ticket(), d3.get(), now).ok());
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0, 40, 80, 120}));
}

TEST(SampleBufferVideoFeedTest, AnOversizedGroupOfPicturesCannotBeRecovered) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(
      renderer, SampleBufferVideoFeedConfig{.max_recovery_bytes = 100});
  const SampleBuffer key = MakeSample(0, 40, true, 60);
  const SampleBuffer d1 = MakeSample(40, 40, false, 60);
  const SampleBuffer d2 = MakeSample(80, 40, false, 60);
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).ok());
  ASSERT_TRUE(feed.Enqueue(feed.Ticket(), d1.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(feed.JournalSize(), 0U);
  const uint64_t before = feed.Ticket();
  renderer.requires_flush = true;
  EXPECT_EQ(feed.Enqueue(before, d2.get(), MediaTime::Zero()).code(),
            absl::StatusCode::kDataLoss);
  EXPECT_NE(feed.Ticket(), before);
  EXPECT_TRUE(feed.NeedsKeyFrame());
  EXPECT_EQ(feed.Stats().unrecoverable, 1U);
  EXPECT_EQ(feed.Enqueue(before, d2.get(), MediaTime::Zero()).code(),
            absl::StatusCode::kAborted);
  EXPECT_EQ(feed.Enqueue(feed.Ticket(), d2.get(), MediaTime::Zero()).code(),
            absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).ok());
}

TEST(SampleBufferVideoFeedTest, AFlushRightAfterInvalidationNeedsNoRecovery) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  renderer.requires_flush = true;
  const SampleBuffer key = MakeSample(0, 40, true);
  EXPECT_TRUE(feed.Enqueue(feed.Ticket(), key.get(), MediaTime::Zero()).ok());
  EXPECT_EQ(feed.Stats().recoveries, 1U);
  EXPECT_EQ(feed.Stats().refed, 0U);
  EXPECT_EQ(PtsOf(renderer), (std::vector<int64_t>{0}));
}

uint32_t SeekSeed() { return 1234; }

void RunSeek(SampleBufferVideoFeed& feed, FakeRenderer& renderer,
             int64_t target) {
  constexpr int64_t kGopMs = 400;
  constexpr int64_t kFrameMs = 40;
  const uint64_t stale = feed.Ticket();
  const uint64_t ticket = feed.Flush();
  const int64_t key_pts = target - (target % kGopMs);
  const int64_t last_pts = target + (3 * kFrameMs);
  const SampleBuffer leftover = MakeSample(target + 10'000, kFrameMs, false);
  EXPECT_EQ(
      feed.Enqueue(stale, leftover.get(), MediaTime::FromMilliseconds(target))
          .code(),
      absl::StatusCode::kAborted);
  std::vector<SampleBuffer> keep;
  for (int64_t pts = key_pts; pts <= last_pts; pts += kFrameMs) {
    keep.push_back(MakeSample(pts, kFrameMs, pts == key_pts));
    ASSERT_TRUE(feed.Enqueue(ticket, keep.back().get(),
                             MediaTime::FromMilliseconds(target))
                    .ok());
  }
  const std::vector<int64_t> shown = PtsOf(renderer);
  ASSERT_FALSE(shown.empty());
  EXPECT_EQ(shown.front(), key_pts);
  EXPECT_EQ(shown.back(), last_pts - ((last_pts - key_pts) % kFrameMs));
}

TEST(SampleBufferVideoFeedTest, HundredRandomSeeksNeverLetAStaleFrameThrough) {
  FakeRenderer renderer;
  SampleBufferVideoFeed feed(renderer);
  std::mt19937 random(SeekSeed());
  for (int seek = 0; seek < 100; ++seek) {
    RunSeek(feed, renderer, static_cast<int64_t>(random() % 60'000));
  }
  EXPECT_EQ(feed.Stats().stale, 100U);
  EXPECT_EQ(renderer.flushes, 100);
}

}
}
