#include "umbra/drm/encrypted_events.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/drm/drm.h"

namespace umbra::drm {
namespace {

KeyId Kid(uint8_t fill) {
  KeyId key_id{};
  key_id.fill(fill);
  return key_id;
}

std::string Text(const std::vector<uint8_t>& bytes) {
  return {bytes.begin(), bytes.end()};
}

TEST(EncryptedEventsTest, KeyIdsInitDataUsesUnpaddedBase64Url) {
  const std::vector<KeyId> key_ids = {Kid(0xfb), Kid(0x00)};
  EXPECT_EQ(KeyIdsInitData(key_ids),
            R"({"kids":["-_v7-_v7-_v7-_v7-_v7-w","AAAAAAAAAAAAAAAAAAAAAA"]})");
}

TEST(EncryptedEventsTest, RaisesOneEventPerNewKeyId) {
  EncryptedEventTracker tracker;
  ASSERT_TRUE(tracker.OnKeyId(Kid(1)).has_value());
  EXPECT_FALSE(tracker.OnKeyId(Kid(1)).has_value());
  ASSERT_TRUE(tracker.OnKeyId(Kid(2)).has_value());
  EXPECT_FALSE(tracker.OnKeyId(Kid(2)).has_value());
  EXPECT_FALSE(tracker.OnKeyId(Kid(1)).has_value());
}

TEST(EncryptedEventsTest, FallsBackToKeyIdsWithoutProtectionHeaders) {
  EncryptedEventTracker tracker;
  const auto event = tracker.OnKeyId(Kid(0));
  ASSERT_TRUE(event.has_value());
  EXPECT_EQ(event->init_data_type, InitDataType::kKeyIds);
  EXPECT_EQ(Text(event->init_data), R"({"kids":["AAAAAAAAAAAAAAAAAAAAAA"]})");
  EXPECT_EQ(event->key_id, Kid(0));
}

TEST(EncryptedEventsTest, ConcatenatesHeadersThatApplyToTheKeyId) {
  EncryptedEventTracker tracker;
  const std::vector<ProtectionHeaderBox> headers = {
      {.key_ids = {}, .box = {'a'}},
      {.key_ids = {Kid(1)}, .box = {'b'}},
      {.key_ids = {Kid(2)}, .box = {'c'}},
      {.key_ids = {Kid(1), Kid(2)}, .box = {'d'}},
  };
  tracker.AddProtectionHeaders(headers);
  tracker.AddProtectionHeaders(headers);
  const auto first = tracker.OnKeyId(Kid(1));
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(first->init_data_type, InitDataType::kCenc);
  EXPECT_EQ(Text(first->init_data), "abd");
  const auto second = tracker.OnKeyId(Kid(2));
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(Text(second->init_data), "acd");
}

TEST(EncryptedEventsTest, BoundsTrackedHeadersAndKeyIds) {
  EncryptedEventTracker tracker;
  std::vector<ProtectionHeaderBox> headers;
  for (size_t index = 0; index <= kMaxTrackedProtectionHeaders; ++index) {
    headers.push_back(
        {.key_ids = {}, .box = {static_cast<uint8_t>(index & 0xff)}});
  }
  tracker.AddProtectionHeaders(headers);
  const auto event = tracker.OnKeyId(Kid(0));
  ASSERT_TRUE(event.has_value());
  EXPECT_EQ(event->init_data.size(), kMaxTrackedProtectionHeaders);
  for (size_t index = 1; index < kMaxTrackedKeyIds; ++index) {
    KeyId key_id{};
    key_id[0] = static_cast<uint8_t>(index >> 8);
    key_id[1] = static_cast<uint8_t>(index & 0xff);
    key_id[2] = 1;
    ASSERT_TRUE(tracker.OnKeyId(key_id).has_value());
  }
  EXPECT_FALSE(tracker.OnKeyId(Kid(0xee)).has_value());
}

}
}
