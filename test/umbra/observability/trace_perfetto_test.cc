#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/observability/category.h"
#include "umbra/observability/trace.h"

namespace umbra::observability {
namespace {

struct Field {
  std::uint32_t number = 0;
  std::uint32_t wire_type = 0;
  std::uint64_t integer = 0;
  std::string bytes;
};

std::optional<std::uint64_t> ReadVarint(std::string_view data,
                                        std::size_t& offset) {
  std::uint64_t value = 0;
  for (int shift = 0; shift < 64; shift += 7) {
    if (offset >= data.size()) {
      return std::nullopt;
    }
    const auto byte = static_cast<std::uint8_t>(data[offset++]);
    value |= std::uint64_t{byte & 0x7FU} << shift;
    if ((byte & 0x80U) == 0) {
      return value;
    }
  }
  return std::nullopt;
}

std::vector<Field> Decode(std::string_view data) {
  std::vector<Field> fields;
  std::size_t offset = 0;
  while (offset < data.size()) {
    const auto tag = ReadVarint(data, offset);
    if (!tag.has_value()) {
      ADD_FAILURE() << "truncated tag";
      return {};
    }
    Field field;
    field.number = static_cast<std::uint32_t>(*tag >> 3);
    field.wire_type = static_cast<std::uint32_t>(*tag & 7);
    if (field.wire_type == 0) {
      const auto value = ReadVarint(data, offset);
      if (!value.has_value()) {
        ADD_FAILURE() << "truncated varint";
        return {};
      }
      field.integer = *value;
    } else if (field.wire_type == 1) {
      if (data.size() - offset < 8) {
        ADD_FAILURE() << "truncated fixed64";
        return {};
      }
      for (int byte = 0; byte < 8; ++byte) {
        field.integer |=
            std::uint64_t{static_cast<std::uint8_t>(data[offset + byte])}
            << (byte * 8);
      }
      offset += 8;
    } else if (field.wire_type == 2) {
      const auto length = ReadVarint(data, offset);
      if (!length.has_value() || data.size() - offset < *length) {
        ADD_FAILURE() << "truncated bytes";
        return {};
      }
      field.bytes = std::string(data.substr(offset, *length));
      offset += *length;
    } else {
      ADD_FAILURE() << "unexpected wire type " << field.wire_type;
      return {};
    }
    fields.push_back(field);
  }
  return fields;
}

const Field* Find(const std::vector<Field>& fields, std::uint32_t number) {
  for (const Field& field : fields) {
    if (field.number == number) {
      return &field;
    }
  }
  return nullptr;
}

std::vector<std::uint64_t> All(const std::vector<Field>& fields,
                               std::uint32_t number) {
  std::vector<std::uint64_t> values;
  for (const Field& field : fields) {
    if (field.number == number) {
      values.push_back(field.integer);
    }
  }
  return values;
}

struct Packet {
  std::vector<Field> fields;
  std::vector<Field> descriptor;
  std::vector<Field> event;
};

std::vector<Packet> Packets(const std::string& trace) {
  std::vector<Packet> packets;
  for (const Field& field : Decode(trace)) {
    EXPECT_EQ(field.number, 1U);
    EXPECT_EQ(field.wire_type, 2U);
    Packet packet;
    packet.fields = Decode(field.bytes);
    const Field* sequence = Find(packet.fields, 10);
    EXPECT_NE(sequence, nullptr);
    if (sequence != nullptr) {
      EXPECT_EQ(sequence->integer, 1U);
    }
    if (const Field* descriptor = Find(packet.fields, 60)) {
      packet.descriptor = Decode(descriptor->bytes);
    }
    if (const Field* event = Find(packet.fields, 11)) {
      packet.event = Decode(event->bytes);
    }
    packets.push_back(packet);
  }
  return packets;
}

std::string Text(const std::vector<Field>& fields, std::uint32_t number) {
  const Field* field = Find(fields, number);
  return field != nullptr ? field->bytes : std::string();
}

std::uint64_t Integer(const std::vector<Field>& fields, std::uint32_t number) {
  const Field* field = Find(fields, number);
  return field != nullptr ? field->integer : 0;
}

TraceEvent Event(std::uint64_t timestamp, std::uint32_t thread,
                 Category category, TracePhase phase, const char* name,
                 std::int64_t value = 0) {
  return {.timestamp_ns = timestamp,
          .thread = thread,
          .category = category,
          .phase = phase,
          .name = name,
          .value = value};
}

TEST(TracePerfettoTest, EmptyTraceDescribesOnlyTheProcess) {
  const auto packets = Packets(FormatTracePerfetto({}, 4242));
  ASSERT_EQ(packets.size(), 1U);
  EXPECT_EQ(Integer(packets[0].fields, 13), 1U);
  const auto process = Decode(Text(packets[0].descriptor, 3));
  EXPECT_EQ(Integer(process, 1), 4242U);
  EXPECT_EQ(Text(process, 6), "lux");
  const std::uint64_t process_track = Integer(packets[0].descriptor, 1);
  EXPECT_NE(process_track, 0U);
}

TEST(TracePerfettoTest, SlicesInstantsAndThreadsBecomeTrackEvents) {
  const std::array<TraceEvent, 4> events = {
      Event(1000, 1, Category::kNet, TracePhase::kBegin, "fetch"),
      Event(1500, 2, Category::kPlayer, TracePhase::kInstant, "seek"),
      Event(2000, 1, Category::kNet, TracePhase::kEnd, "fetch"),
      Event(2500, 1, Category::kDemux, TracePhase::kBegin, "demux_step"),
  };
  const auto packets = Packets(FormatTracePerfetto(events, 7));
  ASSERT_EQ(packets.size(), 7U);
  const std::uint64_t process_track = Integer(packets[0].descriptor, 1);
  std::vector<std::uint64_t> thread_tracks;
  for (std::size_t index = 1; index <= 2; ++index) {
    const auto& descriptor = packets[index].descriptor;
    EXPECT_EQ(Integer(descriptor, 5), process_track);
    const auto thread = Decode(Text(descriptor, 4));
    EXPECT_EQ(Integer(thread, 1), 7U);
    EXPECT_EQ(Integer(thread, 2), index);
    EXPECT_EQ(Text(thread, 5), "lux thread " + std::to_string(index));
    thread_tracks.push_back(Integer(descriptor, 1));
  }
  EXPECT_NE(thread_tracks[0], thread_tracks[1]);
  EXPECT_NE(thread_tracks[0], process_track);

  const auto& begin = packets[3];
  EXPECT_EQ(Integer(begin.fields, 8), 1000U);
  EXPECT_EQ(Integer(begin.event, 9), 1U);
  EXPECT_EQ(Integer(begin.event, 11), thread_tracks[0]);
  EXPECT_EQ(Text(begin.event, 22), "net");
  EXPECT_EQ(Text(begin.event, 23), "fetch");

  const auto& instant = packets[4];
  EXPECT_EQ(Integer(instant.fields, 8), 1500U);
  EXPECT_EQ(Integer(instant.event, 9), 3U);
  EXPECT_EQ(Integer(instant.event, 11), thread_tracks[1]);
  EXPECT_EQ(Text(instant.event, 22), "player");
  EXPECT_EQ(Text(instant.event, 23), "seek");

  const auto& end = packets[5];
  EXPECT_EQ(Integer(end.fields, 8), 2000U);
  EXPECT_EQ(Integer(end.event, 9), 2U);
  EXPECT_EQ(Integer(end.event, 11), thread_tracks[0]);
  EXPECT_EQ(Find(end.event, 23), nullptr);

  EXPECT_EQ(Text(packets[6].event, 23), "demux_step");
  for (std::size_t index = 1; index < packets.size(); ++index) {
    EXPECT_EQ(Find(packets[index].fields, 13), nullptr);
  }
}

TEST(TracePerfettoTest, CountersGetOneTrackEachAndKeepNegativeValues) {
  const std::array<TraceEvent, 4> events = {
      Event(10, 1, Category::kBuffer, TracePhase::kCounter, "buffer_ahead_ms",
            1500),
      Event(20, 2, Category::kAbr, TracePhase::kCounter,
            "bandwidth_estimate_bps", 4'000'000'000'000),
      Event(30, 1, Category::kBuffer, TracePhase::kCounter, "buffer_ahead_ms",
            -250),
      Event(40, 1, Category::kRender, TracePhase::kCounter, "buffer_ahead_ms",
            3),
  };
  const auto packets = Packets(FormatTracePerfetto(events, 1));
  ASSERT_EQ(packets.size(), 10U);
  const std::uint64_t process_track = Integer(packets[0].descriptor, 1);
  std::vector<std::uint64_t> counter_tracks;
  for (std::size_t index = 3; index <= 5; ++index) {
    const auto& descriptor = packets[index].descriptor;
    EXPECT_EQ(Integer(descriptor, 5), process_track);
    ASSERT_NE(Find(descriptor, 8), nullptr);
    EXPECT_EQ(Find(descriptor, 8)->wire_type, 2U);
    counter_tracks.push_back(Integer(descriptor, 1));
  }
  EXPECT_EQ(Text(packets[3].descriptor, 2), "buffer_ahead_ms");
  EXPECT_EQ(Text(packets[4].descriptor, 2), "bandwidth_estimate_bps");
  EXPECT_EQ(Text(packets[5].descriptor, 2), "buffer_ahead_ms");

  const std::array<std::uint64_t, 4> tracks = {
      counter_tracks[0], counter_tracks[1], counter_tracks[0],
      counter_tracks[2]};
  const std::array<std::int64_t, 4> values = {1500, 4'000'000'000'000, -250, 3};
  for (std::size_t index = 0; index < 4; ++index) {
    const auto& event = packets[6 + index].event;
    EXPECT_EQ(Integer(event, 9), 4U);
    EXPECT_EQ(Integer(event, 11), tracks.at(index));
    EXPECT_EQ(static_cast<std::int64_t>(Integer(event, 30)), values.at(index));
    EXPECT_EQ(Find(event, 23), nullptr);
  }
}

TEST(TracePerfettoTest, FlowsAttachToTheEnclosingSliceOnEachThread) {
  const std::array<TraceEvent, 10> events = {
      Event(100, 1, Category::kDemux, TracePhase::kBegin, "append_samples"),
      Event(110, 1, Category::kDemux, TracePhase::kFlowBegin, "sample", 77),
      Event(120, 1, Category::kDemux, TracePhase::kFlowBegin, "sample", -2),
      Event(130, 1, Category::kDemux, TracePhase::kEnd, "append_samples"),
      Event(200, 2, Category::kDecode, TracePhase::kBegin, "write_samples"),
      Event(210, 2, Category::kDecode, TracePhase::kBegin, "inner"),
      Event(220, 2, Category::kDecode, TracePhase::kFlowStep, "sample", 77),
      Event(230, 2, Category::kDecode, TracePhase::kEnd, "inner"),
      Event(240, 2, Category::kDecode, TracePhase::kFlowEnd, "sample", -2),
      Event(250, 2, Category::kDecode, TracePhase::kEnd, "write_samples"),
  };
  const auto packets = Packets(FormatTracePerfetto(events, 1));
  ASSERT_EQ(packets.size(), 9U);
  const auto& append = packets[3].event;
  EXPECT_EQ(Text(append, 23), "append_samples");
  EXPECT_EQ(All(append, 47),
            (std::vector<std::uint64_t>{77, static_cast<std::uint64_t>(-2)}));
  for (const Field& field : append) {
    if (field.number == 47) {
      EXPECT_EQ(field.wire_type, 1U);
    }
  }
  const auto& write = packets[5].event;
  EXPECT_EQ(Text(write, 23), "write_samples");
  EXPECT_TRUE(All(write, 47).empty());
  EXPECT_EQ(All(write, 48),
            (std::vector<std::uint64_t>{static_cast<std::uint64_t>(-2)}));
  const auto& inner = packets[6].event;
  EXPECT_EQ(Text(inner, 23), "inner");
  EXPECT_EQ(All(inner, 47), (std::vector<std::uint64_t>{77}));
  EXPECT_TRUE(All(inner, 48).empty());
}

TEST(TracePerfettoTest, FlowsOutsideASliceBecomeInstants) {
  const std::array<TraceEvent, 3> events = {
      Event(5, 1, Category::kDecode, TracePhase::kEnd, "evicted_begin"),
      Event(10, 1, Category::kDemux, TracePhase::kFlowBegin, "sample", 9),
      Event(20, 1, Category::kRender, TracePhase::kFlowEnd, "sample", 9),
  };
  const auto packets = Packets(FormatTracePerfetto(events, 1));
  ASSERT_EQ(packets.size(), 5U);
  EXPECT_EQ(Integer(packets[2].event, 9), 2U);
  const auto& begin = packets[3].event;
  EXPECT_EQ(Integer(begin, 9), 3U);
  EXPECT_EQ(Text(begin, 22), "demux");
  EXPECT_EQ(Text(begin, 23), "sample");
  EXPECT_EQ(All(begin, 47), (std::vector<std::uint64_t>{9}));
  const auto& end = packets[4].event;
  EXPECT_EQ(Integer(end, 9), 3U);
  EXPECT_EQ(Text(end, 22), "render");
  EXPECT_EQ(All(end, 48), (std::vector<std::uint64_t>{9}));
}

TEST(TracePerfettoTest, RecordedEventsRoundTripThroughTheRing) {
  ClearTrace();
  SetTraceCategoryMask(CategoryBit(Category::kDemux));
  {
    LUX_TRACE(kDemux, "demux_step");
    LUX_TRACE_FLOW_BEGIN(kDemux, "sample", 5);
  }
  const auto events = DumpTrace();
  SetTraceCategoryMask(0);
  ClearTrace();
  const auto packets = Packets(FormatTracePerfetto(events, 3));
  ASSERT_EQ(packets.size(), 4U);
  EXPECT_EQ(Text(packets[2].event, 23), "demux_step");
  EXPECT_EQ(All(packets[2].event, 47), (std::vector<std::uint64_t>{5}));
  EXPECT_EQ(Integer(packets[3].event, 9), 2U);
  EXPECT_LE(Integer(packets[2].fields, 8), Integer(packets[3].fields, 8));
}

}
}
