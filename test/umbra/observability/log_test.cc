#include "umbra/observability/log.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "capturing_sink.h"
#include "gtest/gtest.h"
#include "umbra/base/url_redactor.h"
#include "umbra/observability/category.h"

namespace umbra::observability {
namespace {

class LogTest : public ::testing::Test {
 protected:
  void SetUp() override {
    SetSink(sink_);
    SetRedactor(std::make_shared<const base::UrlRedactor>(
        std::array<std::uint64_t, 2>{1, 2}));
    SetLogLevel(Level::kInfo);
    SetLogCategoryMask(kAllCategories);
  }

  void TearDown() override {
    SetSink(nullptr);
    SetRedactor(nullptr);
    SetLogLevel(Level::kInfo);
    SetLogCategoryMask(kAllCategories);
  }

  std::shared_ptr<CapturingSink> sink_ = std::make_shared<CapturingSink>();
};

int Evaluate(int& counter) { return ++counter; }

TEST_F(LogTest, CapturesCategoryLevelMessageAndStructuredFields) {
  LUX_LOG(kNet, kWarning)
          .Field("throughput_bps", std::int64_t{4'000'000})
          .Field("buffer_ms", 1500U)
          .Field("ratio", 0.5)
          .Field("cached", true)
          .Field("host", "cdn.example.com")
      << "segment " << 7 << " slow";
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].category, Category::kNet);
  EXPECT_EQ(records[0].level, Level::kWarning);
  EXPECT_EQ(records[0].message, "segment 7 slow");
  ASSERT_EQ(records[0].fields.size(), 5U);
  EXPECT_EQ(records[0].fields[0].name, "throughput_bps");
  EXPECT_EQ(std::get<std::int64_t>(records[0].fields[0].value), 4'000'000);
  EXPECT_EQ(std::get<std::uint64_t>(records[0].fields[1].value), 1500U);
  EXPECT_EQ(std::get<double>(records[0].fields[2].value), 0.5);
  EXPECT_TRUE(std::get<bool>(records[0].fields[3].value));
  EXPECT_EQ(std::get<std::string>(records[0].fields[4].value),
            "cdn.example.com");
}

TEST_F(LogTest, ArgumentsAreNotEvaluatedWhenTheLevelIsFilteredOut) {
  int evaluations = 0;
  LUX_LOG(kAbr, kDebug).Field("evaluated", Evaluate(evaluations))
      << Evaluate(evaluations);
  EXPECT_EQ(evaluations, 0);
  EXPECT_TRUE(sink_->Records().empty());
  LUX_LOG(kAbr, kError).Field("evaluated", Evaluate(evaluations))
      << Evaluate(evaluations);
  EXPECT_EQ(evaluations, 2);
  EXPECT_EQ(sink_->Records().size(), 1U);
}

TEST_F(LogTest, ArgumentsAreNotEvaluatedWhenTheCategoryIsFilteredOut) {
  SetLogCategoryMask(CategoryBit(Category::kNet));
  int evaluations = 0;
  LUX_LOG(kBuffer, kError) << Evaluate(evaluations);
  EXPECT_EQ(evaluations, 0);
  LUX_LOG(kNet, kError) << Evaluate(evaluations);
  EXPECT_EQ(evaluations, 1);
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].category, Category::kNet);
}

TEST_F(LogTest, RuntimeLevelAndCategoryFiltersApply) {
  SetLogLevel(Level::kWarning);
  LUX_LOG(kPlayer, kInfo) << "dropped";
  LUX_LOG(kPlayer, kWarning) << "kept warning";
  LUX_LOG(kPlayer, kError) << "kept error";
  ASSERT_EQ(sink_->Records().size(), 2U);
  EXPECT_EQ(GetLogLevel(), Level::kWarning);
  SetLogCategoryMask(0);
  LUX_LOG(kPlayer, kError) << "dropped";
  EXPECT_EQ(sink_->Records().size(), 2U);
  EXPECT_EQ(GetLogCategoryMask(), 0U);
}

TEST_F(LogTest, EveryNLogsTheFirstAndEveryNthHit) {
  for (int i = 0; i < 10; ++i) {
    LUX_LOG_EVERY_N(kDemux, kError, 4).Field("index", i) << "hot";
  }
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), 3U);
  EXPECT_EQ(std::get<std::int64_t>(records[0].fields[0].value), 0);
  EXPECT_EQ(std::get<std::int64_t>(records[1].fields[0].value), 4);
  EXPECT_EQ(std::get<std::int64_t>(records[2].fields[0].value), 8);
}

TEST_F(LogTest, EveryNDoesNotAdvanceWhileFilteredOut) {
  SetLogLevel(Level::kError);
  int evaluations = 0;
  for (int i = 0; i < 5; ++i) {
    LUX_LOG_EVERY_N(kDemux, kInfo, Evaluate(evaluations)) << "hot";
  }
  EXPECT_EQ(evaluations, 0);
}

TEST_F(LogTest, EveryMsAdmitsOneMessageWithinTheInterval) {
  for (int i = 0; i < 50; ++i) {
    LUX_LOG_EVERY_MS(kRender, kError, 3'600'000) << "once";
  }
  EXPECT_EQ(sink_->Records().size(), 1U);
  for (int i = 0; i < 3; ++i) {
    LUX_LOG_EVERY_MS(kRender, kError, 0) << "always";
  }
  EXPECT_EQ(sink_->Records().size(), 4U);
}

TEST_F(LogTest, InvalidFieldNamesAreReplaced) {
  LUX_LOG(kText, kError).Field("BadName", 1).Field("good_name_ms", 2);
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].fields[0].name, "invalid_field_name");
  EXPECT_EQ(records[0].fields[1].name, "good_name_ms");
  EXPECT_TRUE(internal::IsLowerSnakeCase("throughput_bps"));
  EXPECT_FALSE(internal::IsLowerSnakeCase("Throughput"));
  EXPECT_FALSE(internal::IsLowerSnakeCase("a__b"));
  EXPECT_FALSE(internal::IsLowerSnakeCase("trailing_"));
  EXPECT_FALSE(internal::IsLowerSnakeCase(""));
}

TEST_F(LogTest, RedactsStringFieldsBeforeReplacingInvalidNames) {
  LUX_LOG(kNet, kError).Field("Authorization", "Bearer abc");
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), 1U);
  ASSERT_EQ(records[0].fields.size(), 1U);
  EXPECT_EQ(records[0].fields[0].name, "invalid_field_name");
  EXPECT_EQ(std::get<std::string>(records[0].fields[0].value), "[redacted]");
}

TEST_F(LogTest, RedactsUrlsAndCredentialsInMessagesAndFields) {
  LUX_LOG(kNet, kError)
          .Field(
              "segment_url",
              "https://user:pw@cdn.example.com/a/tok123/seg.m4s?sig=abc#frag")
          .Field("authorization", "Bearer abc")
          .Field("license_body", "challenge-bytes")
      << "failed https://cdn.example.com/x/secret?token=zzz and Cookie: sid=9";
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), 1U);
  std::string everything = records[0].message;
  for (const LogField& field : records[0].fields) {
    if (const auto* text = std::get_if<std::string>(&field.value)) {
      everything += *text;
    }
  }
  for (const std::string secret :
       {"pw", "tok123", "seg.m4s", "sig=abc", "frag", "Bearer", "challenge",
        "secret", "zzz", "sid=9"}) {
    EXPECT_EQ(everything.find(secret), std::string::npos) << secret;
  }
  EXPECT_NE(everything.find("https://cdn.example.com [url:"),
            std::string::npos);
}

TEST_F(LogTest, RedactsSrtCredentialsFromLogs) {
  LUX_LOG(kNet, kError)
          .Field("srt_passphrase", "field-secret")
          .Field("source_url",
                 "srt://user:password@example.com:9000?"
                 "passphrase=url-secret")
      << "connect failed passphrase=message-secret";
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].message, "connect failed passphrase=[redacted]");
  ASSERT_EQ(records[0].fields.size(), 2U);
  EXPECT_EQ(std::get<std::string>(records[0].fields[0].value), "[redacted]");
  const auto& url = std::get<std::string>(records[0].fields[1].value);
  EXPECT_EQ(url.find("password"), std::string::npos);
  EXPECT_EQ(url.find("url-secret"), std::string::npos);
}

TEST_F(LogTest, EachThreadSeesItsOwnMessagesInProgramOrder) {
  constexpr int kThreads = 4;
  constexpr int kMessages = 200;
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([] {
      for (int i = 0; i < kMessages; ++i) {
        LUX_LOG(kPort, kError).Field("index", i) << "tick";
      }
    });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
  const auto records = sink_->Records();
  ASSERT_EQ(records.size(), static_cast<std::size_t>(kThreads * kMessages));
  std::map<std::uint32_t, std::int64_t> next_index;
  std::map<std::uint32_t, std::uint64_t> last_sequence;
  for (const LogRecord& record : records) {
    const std::int64_t index = std::get<std::int64_t>(record.fields[0].value);
    EXPECT_EQ(index, next_index[record.thread]++);
    const auto found = last_sequence.find(record.thread);
    if (found != last_sequence.end()) {
      EXPECT_GT(record.sequence, found->second);
    }
    last_sequence[record.thread] = record.sequence;
  }
  EXPECT_EQ(next_index.size(), static_cast<std::size_t>(kThreads));
}

TEST_F(LogTest, WithoutASinkNothingIsEmitted) {
  SetSink(nullptr);
  LUX_LOG(kNet, kError) << "nowhere";
  EXPECT_TRUE(sink_->Records().empty());
}

TEST(CategoryTest, TheSharedVocabularyRoundTrips) {
  const std::vector<std::string> names = {
      "net",   "manifest", "abr", "buffer", "demux",    "decode", "render",
      "audio", "text",     "ads", "drm",    "settings", "player", "port"};
  ASSERT_EQ(names.size(), kCategoryCount);
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto category = ParseCategory(names[i]);
    ASSERT_TRUE(category.has_value()) << names[i];
    EXPECT_EQ(static_cast<std::size_t>(*category), i);
    EXPECT_EQ(CategoryName(*category), names[i]);
  }
  EXPECT_FALSE(ParseCategory("network").has_value());
  EXPECT_EQ(LevelName(Level::kWarning), "warning");
}

class LogOutputTest : public LogTest {
 protected:
  void SetUp() override {
    LogTest::SetUp();
    SetSink(nullptr);
  }

  std::shared_ptr<CapturingSink> first_ = std::make_shared<CapturingSink>();
  std::shared_ptr<CapturingSink> second_ = std::make_shared<CapturingSink>();
};

TEST_F(LogOutputTest, ReceivesRedactedRecordsOnlyWhileAttached) {
  LUX_LOG(kNet, kWarning) << "before";
  {
    const ScopedLogOutput output(first_);
    LUX_LOG(kNet, kWarning)
        << "failed https://user:secret@example.com/a.mp4?token=hidden";
  }
  LUX_LOG(kNet, kWarning) << "after";
  const auto records = first_->Records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].message.find("hidden"), std::string::npos);
  EXPECT_EQ(records[0].message.find("secret"), std::string::npos);
}

TEST_F(LogOutputTest, TheNewestOutputReceivesEachRecordOnce) {
  const ScopedLogOutput first(first_);
  {
    const ScopedLogOutput second(second_);
    LUX_LOG(kNet, kWarning) << "both attached";
  }
  LUX_LOG(kNet, kWarning) << "first only";
  ASSERT_EQ(second_->Records().size(), 1U);
  EXPECT_EQ(second_->Records()[0].message, "both attached");
  ASSERT_EQ(first_->Records().size(), 1U);
  EXPECT_EQ(first_->Records()[0].message, "first only");
}

TEST_F(LogOutputTest, OutputsMayBeDetachedInAnyOrder) {
  auto first = std::make_unique<ScopedLogOutput>(first_);
  const ScopedLogOutput second(second_);
  first.reset();
  LUX_LOG(kNet, kWarning) << "still delivered";
  EXPECT_TRUE(first_->Records().empty());
  EXPECT_EQ(second_->Records().size(), 1U);
}

TEST_F(LogOutputTest, EachOutputAdmitsItsOwnLevelAndCategories) {
  const ScopedLogOutput first(
      first_, {.level = Level::kVerbose, .categories = kAllCategories});
  const ScopedLogOutput second(
      second_,
      {.level = Level::kError, .categories = CategoryBit(Category::kNet)});
  LUX_LOG(kNet, kError) << "newest admits";
  LUX_LOG(kText, kError) << "other category";
  LUX_LOG(kNet, kWarning) << "below the newest";
  ASSERT_EQ(second_->Records().size(), 1U);
  EXPECT_EQ(second_->Records()[0].message, "newest admits");
  ASSERT_EQ(first_->Records().size(), 2U);
  EXPECT_EQ(first_->Records()[0].message, "other category");
  EXPECT_EQ(first_->Records()[1].message, "below the newest");
}

TEST_F(LogOutputTest, TheGateFollowsTheAttachedFiltersAndIsRestored) {
  SetLogLevel(Level::kWarning);
  {
    ScopedLogOutput output(
        first_, {.level = Level::kError, .categories = kAllCategories});
    EXPECT_EQ(GetLogLevel(), Level::kError);
    output.SetFilter(
        {.level = Level::kDebug, .categories = CategoryBit(Category::kNet)});
    EXPECT_EQ(GetLogLevel(), Level::kDebug);
    EXPECT_EQ(GetLogCategoryMask(), CategoryBit(Category::kNet));
  }
  EXPECT_EQ(GetLogLevel(), Level::kWarning);
  EXPECT_EQ(GetLogCategoryMask(), kAllCategories);
  SetLogLevel(Level::kInfo);
}

TEST_F(LogOutputTest, ARecordLoggedByTheOutputItselfIsDropped) {
  class LoggingSink final : public Sink {
   public:
    void Write(const LogRecord& record) override {
      static_cast<void>(record);
      ++writes;
      LUX_LOG(kNet, kError) << "from the output";
    }
    int writes = 0;
  };
  auto logging = std::make_shared<LoggingSink>();
  const ScopedLogOutput output(logging);
  LUX_LOG(kNet, kError) << "outer";
  EXPECT_EQ(logging->writes, 1);
}

TEST_F(LogOutputTest, AnInstalledSinkTakesPrecedence) {
  const ScopedLogOutput output(first_);
  SetSink(sink_);
  LUX_LOG(kNet, kWarning) << "to the sink";
  EXPECT_TRUE(first_->Records().empty());
  EXPECT_EQ(sink_->Records().size(), 1U);
}

}
}
