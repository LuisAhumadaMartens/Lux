#include "umbra/pipeline/sample_ledger.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"

namespace umbra::pipeline {
namespace {

using penumbra::SharedBytes;
using penumbra::StreamType;

TEST(SampleLedgerTest, CountsSharedBytesOnceUntilTheLastHolderReleasesThem) {
  const auto ledger = std::make_shared<SampleLedger>();
  std::optional<SharedBytes> queued =
      ledger->Charge(StreamType::kVideo, SharedBytes::Adopt({1, 2, 3, 4}));
  std::optional<SharedBytes> at_port = queued;
  std::optional<SharedBytes> slice = queued->Slice(1, 2);
  EXPECT_EQ(ledger->Bytes(StreamType::kVideo), 4U);
  ASSERT_TRUE(slice.has_value());
  EXPECT_EQ(slice->span().front(), 2);

  queued.reset();
  at_port.reset();
  EXPECT_EQ(ledger->Bytes(StreamType::kVideo), 4U);
  slice.reset();
  EXPECT_EQ(ledger->Bytes(StreamType::kVideo), 0U);
}

TEST(SampleLedgerTest, KeepsAudioAndVideoApart) {
  const auto ledger = std::make_shared<SampleLedger>();
  const SharedBytes audio =
      ledger->Charge(StreamType::kAudio, SharedBytes::Adopt({1}));
  const SharedBytes video =
      ledger->Charge(StreamType::kVideo, SharedBytes::Adopt({1, 2}));
  EXPECT_EQ(ledger->Bytes(StreamType::kAudio), 1U);
  EXPECT_EQ(ledger->Bytes(StreamType::kVideo), 2U);
}

TEST(SampleLedgerTest, KeepsTheBytesReadableAfterTheOwnerLetsGo) {
  auto ledger = std::make_shared<SampleLedger>();
  const SharedBytes bytes =
      ledger->Charge(StreamType::kVideo, SharedBytes::Adopt({7, 8}));
  const SharedBytes empty = ledger->Charge(StreamType::kVideo, SharedBytes());
  ledger.reset();
  EXPECT_EQ(std::vector<std::uint8_t>(bytes.span().begin(), bytes.span().end()),
            (std::vector<std::uint8_t>{7, 8}));
  EXPECT_TRUE(empty.empty());
}

}
}
