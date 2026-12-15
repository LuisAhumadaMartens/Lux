#include "penumbra/apple/sample_buffer_video_feed.h"

#include <CoreFoundation/CFArray.h>
#include <CoreFoundation/CFBase.h>
#include <CoreFoundation/CFDictionary.h>
#include <CoreFoundation/CFNumber.h>
#include <CoreMedia/CMSampleBuffer.h>
#include <CoreMedia/CMTime.h>

#include <bit>
#include <cstddef>
#include <cstdint>

#include "absl/status/status.h"
#include "penumbra/apple/core_media_convert.h"
#include "penumbra/interface/media_time.h"

namespace penumbra::apple {
namespace {

CFMutableDictionaryRef AttachmentsOf(CMSampleBufferRef buffer, bool create) {
  CFArrayRef array =
      CMSampleBufferGetSampleAttachmentsArray(buffer, create ? 1 : 0);
  if (array == nullptr || CFArrayGetCount(array) == 0) {
    return nullptr;
  }
  return std::bit_cast<CFMutableDictionaryRef>(
      std::bit_cast<uintptr_t>(CFArrayGetValueAtIndex(array, 0)));
}

bool HasFlag(CMSampleBufferRef buffer, CFStringRef key) {
  CFMutableDictionaryRef attachments = AttachmentsOf(buffer, false);
  return attachments != nullptr &&
         CFDictionaryGetValue(attachments, key) == kCFBooleanTrue;
}

bool IsKeyFrame(CMSampleBufferRef buffer) {
  return !HasFlag(buffer, kCMSampleAttachmentKey_NotSync);
}

CMTime PresentationEnd(CMSampleBufferRef buffer) {
  const CMTime start = CMSampleBufferGetOutputPresentationTimeStamp(buffer);
  const CMTime duration = CMSampleBufferGetOutputDuration(buffer);
  if (!CMTIME_IS_NUMERIC(start)) {
    return kCMTimeInvalid;
  }
  if (!CMTIME_IS_NUMERIC(duration)) {
    return start;
  }
  return CMTimeAdd(start, duration);
}

bool MarkIfLate(CMSampleBufferRef buffer, MediaTime now) {
  if (!now.is_finite()) {
    return false;
  }
  const CMTime end = PresentationEnd(buffer);
  if (!CMTIME_IS_NUMERIC(end) || CMTimeCompare(end, ToCoreMediaTime(now)) > 0) {
    return false;
  }
  if (HasFlag(buffer, kCMSampleAttachmentKey_DoNotDisplay)) {
    return false;
  }
  CFMutableDictionaryRef attachments = AttachmentsOf(buffer, true);
  if (attachments == nullptr) {
    return false;
  }
  CFDictionarySetValue(attachments, kCMSampleAttachmentKey_DoNotDisplay,
                       kCFBooleanTrue);
  return true;
}

}

SampleBufferVideoFeed::SampleBufferVideoFeed(
    SampleBufferVideoRenderer& renderer, SampleBufferVideoFeedConfig config)
    : renderer_(renderer), config_(config) {}

uint64_t SampleBufferVideoFeed::Flush() {
  renderer_.Flush();
  journal_.clear();
  journal_bytes_ = 0;
  journal_overflowed_ = false;
  recovering_ = false;
  needs_key_frame_ = true;
  cursor_ = 0;
  return ++ticket_;
}

void SampleBufferVideoFeed::Submit(CMSampleBufferRef buffer, MediaTime now) {
  if (MarkIfLate(buffer, now)) {
    ++stats_.late;
  }
  renderer_.Enqueue(buffer);
}

absl::Status SampleBufferVideoFeed::BeginRecovery() {
  ++stats_.recoveries;
  renderer_.Flush();
  if (journal_overflowed_) {
    ++stats_.unrecoverable;
    journal_.clear();
    journal_bytes_ = 0;
    journal_overflowed_ = false;
    needs_key_frame_ = true;
    recovering_ = false;
    ++ticket_;
    return absl::DataLossError(
        "The decoder session was lost and the frames since the last key frame "
        "are gone; restart "
        "from a key frame");
  }
  recovering_ = !journal_.empty();
  cursor_ = 0;
  return absl::OkStatus();
}

absl::Status SampleBufferVideoFeed::Resume(MediaTime now) {
  while (cursor_ < journal_.size() && renderer_.ReadyForMoreMediaData()) {
    Submit(journal_[cursor_].buffer.get(), now);
    ++stats_.refed;
    ++cursor_;
  }
  if (cursor_ < journal_.size()) {
    return absl::ResourceExhaustedError(
        "The renderer is not ready for the frames being re-fed");
  }
  recovering_ = false;
  return absl::OkStatus();
}

absl::Status SampleBufferVideoFeed::Pump(MediaTime now) {
  if (!recovering_) {
    return absl::OkStatus();
  }
  if (absl::Status failure = renderer_.Status(); !failure.ok()) {
    return failure;
  }
  return Resume(now);
}

absl::Status SampleBufferVideoFeed::Enqueue(uint64_t ticket,
                                            CMSampleBufferRef buffer,
                                            MediaTime now) {
  if (ticket != ticket_) {
    ++stats_.stale;
    return absl::AbortedError("The sample belongs to a flushed ticket");
  }
  if (buffer == nullptr) {
    return absl::InvalidArgumentError("A sample buffer is required");
  }
  if (absl::Status failure = renderer_.Status(); !failure.ok()) {
    return failure;
  }
  const bool key_frame = IsKeyFrame(buffer);
  if (needs_key_frame_ && !key_frame) {
    return absl::FailedPreconditionError(
        "The first sample after a flush must be a key frame");
  }
  if (!recovering_ && renderer_.RequiresFlushToResumeDecoding()) {
    if (absl::Status lost = BeginRecovery(); !lost.ok()) {
      return lost;
    }
  }
  if (recovering_) {
    if (absl::Status pending = Resume(now); !pending.ok()) {
      return pending;
    }
  }
  if (!renderer_.ReadyForMoreMediaData()) {
    return absl::ResourceExhaustedError(
        "The renderer is not ready for more media data");
  }
  if (key_frame) {
    journal_.clear();
    journal_bytes_ = 0;
    journal_overflowed_ = false;
    needs_key_frame_ = false;
  }
  const size_t bytes = CMSampleBufferGetTotalSampleSize(buffer);
  if (!journal_overflowed_) {
    if (journal_bytes_ + bytes > config_.max_recovery_bytes) {
      journal_overflowed_ = true;
      journal_.clear();
      journal_bytes_ = 0;
    } else {
      CFRetain(buffer);
      journal_.push_back(Entry{.buffer = SampleBuffer(buffer), .bytes = bytes});
      journal_bytes_ += bytes;
    }
  }
  Submit(buffer, now);
  ++stats_.enqueued;
  return absl::OkStatus();
}

}
