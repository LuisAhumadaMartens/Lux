#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/observability/category.h"
#include "umbra/observability/trace.h"

namespace umbra::observability {
namespace {

constexpr std::uint32_t kVarint = 0;
constexpr std::uint32_t kFixed64 = 1;
constexpr std::uint32_t kLengthDelimited = 2;

constexpr std::uint32_t kTracePacket = 1;

constexpr std::uint32_t kPacketTimestamp = 8;
constexpr std::uint32_t kPacketSequenceId = 10;
constexpr std::uint32_t kPacketTrackEvent = 11;
constexpr std::uint32_t kPacketSequenceFlags = 13;
constexpr std::uint32_t kPacketTrackDescriptor = 60;

constexpr std::uint32_t kTrackUuid = 1;
constexpr std::uint32_t kTrackName = 2;
constexpr std::uint32_t kTrackProcess = 3;
constexpr std::uint32_t kTrackThread = 4;
constexpr std::uint32_t kTrackParentUuid = 5;
constexpr std::uint32_t kTrackCounter = 8;

constexpr std::uint32_t kProcessPid = 1;
constexpr std::uint32_t kProcessName = 6;

constexpr std::uint32_t kThreadPid = 1;
constexpr std::uint32_t kThreadTid = 2;
constexpr std::uint32_t kThreadName = 5;

constexpr std::uint32_t kEventType = 9;
constexpr std::uint32_t kEventTrackUuid = 11;
constexpr std::uint32_t kEventCategories = 22;
constexpr std::uint32_t kEventName = 23;
constexpr std::uint32_t kEventCounterValue = 30;
constexpr std::uint32_t kEventFlowIds = 47;
constexpr std::uint32_t kEventTerminatingFlowIds = 48;

constexpr std::uint64_t kSliceBegin = 1;
constexpr std::uint64_t kSliceEnd = 2;
constexpr std::uint64_t kInstant = 3;
constexpr std::uint64_t kCounter = 4;

constexpr std::uint64_t kIncrementalStateCleared = 1;
constexpr std::uint64_t kSequenceId = 1;

constexpr std::uint64_t kProcessTrack = 1;
constexpr std::uint64_t kThreadTrackBase = std::uint64_t{1} << 32;
constexpr std::uint64_t kCounterTrackBase = std::uint64_t{2} << 32;

void PutVarint(std::uint64_t value, std::string& out) {
  while (value >= 0x80) {
    out += static_cast<char>((value & 0x7F) | 0x80);
    value >>= 7;
  }
  out += static_cast<char>(value);
}

void PutTag(std::uint32_t field, std::uint32_t wire_type, std::string& out) {
  PutVarint((std::uint64_t{field} << 3) | wire_type, out);
}

void PutUint(std::uint32_t field, std::uint64_t value, std::string& out) {
  PutTag(field, kVarint, out);
  PutVarint(value, out);
}

void PutInt(std::uint32_t field, std::int64_t value, std::string& out) {
  PutUint(field, static_cast<std::uint64_t>(value), out);
}

void PutFixed64(std::uint32_t field, std::uint64_t value, std::string& out) {
  PutTag(field, kFixed64, out);
  for (int byte = 0; byte < 8; ++byte) {
    out += static_cast<char>((value >> (byte * 8)) & 0xFF);
  }
}

void PutBytes(std::uint32_t field, std::string_view value, std::string& out) {
  PutTag(field, kLengthDelimited, out);
  PutVarint(value.size(), out);
  out += value;
}

struct Pending {
  const TraceEvent* event = nullptr;
  std::uint64_t type = kInstant;
  std::uint64_t track = 0;
  const char* name = nullptr;
  std::vector<std::uint64_t> flows;
  std::vector<std::uint64_t> terminating_flows;
};

Pending MakePending(const TraceEvent& event, std::uint64_t type,
                    std::uint64_t track, const char* name) {
  Pending pending;
  pending.event = &event;
  pending.type = type;
  pending.track = track;
  pending.name = name;
  return pending;
}

std::uint64_t ThreadTrack(std::uint32_t thread) {
  return kThreadTrackBase + thread;
}

void PutPacket(const std::string& body, bool first, std::string& out) {
  std::string packet;
  if (first) {
    PutUint(kPacketSequenceFlags, kIncrementalStateCleared, packet);
  }
  PutUint(kPacketSequenceId, kSequenceId, packet);
  packet += body;
  PutBytes(kTracePacket, packet, out);
}

std::string ProcessDescriptor(std::uint32_t process_id) {
  std::string process;
  PutInt(kProcessPid, process_id, process);
  PutBytes(kProcessName, "lux", process);
  std::string track;
  PutUint(kTrackUuid, kProcessTrack, track);
  PutBytes(kTrackProcess, process, track);
  std::string body;
  PutBytes(kPacketTrackDescriptor, track, body);
  return body;
}

std::string ThreadDescriptor(std::uint32_t process_id, std::uint32_t thread) {
  std::string descriptor;
  PutInt(kThreadPid, process_id, descriptor);
  PutInt(kThreadTid, thread, descriptor);
  PutBytes(kThreadName, "lux thread " + std::to_string(thread), descriptor);
  std::string track;
  PutUint(kTrackUuid, ThreadTrack(thread), track);
  PutUint(kTrackParentUuid, kProcessTrack, track);
  PutBytes(kTrackThread, descriptor, track);
  std::string body;
  PutBytes(kPacketTrackDescriptor, track, body);
  return body;
}

std::string CounterDescriptor(std::uint64_t uuid, std::string_view name) {
  std::string track;
  PutUint(kTrackUuid, uuid, track);
  PutBytes(kTrackName, name, track);
  PutUint(kTrackParentUuid, kProcessTrack, track);
  PutBytes(kTrackCounter, "", track);
  std::string body;
  PutBytes(kPacketTrackDescriptor, track, body);
  return body;
}

std::string EventPacket(const Pending& pending) {
  const TraceEvent& event = *pending.event;
  std::string track_event;
  PutUint(kEventType, pending.type, track_event);
  PutUint(kEventTrackUuid, pending.track, track_event);
  if (pending.type == kSliceBegin || pending.type == kInstant) {
    PutBytes(kEventCategories, CategoryName(event.category), track_event);
    PutBytes(kEventName, pending.name != nullptr ? pending.name : "",
             track_event);
  }
  if (pending.type == kCounter) {
    PutInt(kEventCounterValue, event.value, track_event);
  }
  for (const std::uint64_t flow : pending.flows) {
    PutFixed64(kEventFlowIds, flow, track_event);
  }
  for (const std::uint64_t flow : pending.terminating_flows) {
    PutFixed64(kEventTerminatingFlowIds, flow, track_event);
  }
  std::string body;
  PutUint(kPacketTimestamp, event.timestamp_ns, body);
  PutBytes(kPacketTrackEvent, track_event, body);
  return body;
}

}

std::string FormatTracePerfetto(std::span<const TraceEvent> events,
                                std::uint32_t process_id) {
  std::map<std::uint32_t, std::vector<std::size_t>> open_slices;
  std::map<std::pair<Category, std::string_view>, std::uint64_t> counters;
  std::vector<std::pair<std::uint64_t, std::string_view>> counter_order;
  std::vector<Pending> pending;
  pending.reserve(events.size());
  for (const TraceEvent& event : events) {
    const std::string_view name = event.name != nullptr ? event.name : "";
    std::vector<std::size_t>& stack = open_slices[event.thread];
    switch (event.phase) {
      case TracePhase::kBegin:
        stack.push_back(pending.size());
        pending.push_back(MakePending(event, kSliceBegin,
                                      ThreadTrack(event.thread), event.name));
        break;
      case TracePhase::kEnd:
        if (!stack.empty()) {
          stack.pop_back();
        }
        pending.push_back(
            MakePending(event, kSliceEnd, ThreadTrack(event.thread), nullptr));
        break;
      case TracePhase::kInstant:
        pending.push_back(MakePending(event, kInstant,
                                      ThreadTrack(event.thread), event.name));
        break;
      case TracePhase::kCounter: {
        const auto [entry, inserted] = counters.try_emplace(
            {event.category, name}, kCounterTrackBase + counters.size());
        if (inserted) {
          counter_order.emplace_back(entry->second, name);
        }
        pending.push_back(MakePending(event, kCounter, entry->second, nullptr));
        break;
      }
      case TracePhase::kFlowBegin:
      case TracePhase::kFlowStep:
      case TracePhase::kFlowEnd: {
        Pending* slice = nullptr;
        if (stack.empty()) {
          pending.push_back(MakePending(event, kInstant,
                                        ThreadTrack(event.thread), event.name));
          slice = &pending.back();
        } else {
          slice = &pending.at(stack.back());
        }
        const auto flow = static_cast<std::uint64_t>(event.value);
        if (event.phase == TracePhase::kFlowEnd) {
          slice->terminating_flows.push_back(flow);
        } else {
          slice->flows.push_back(flow);
        }
        break;
      }
    }
  }

  std::string trace;
  PutPacket(ProcessDescriptor(process_id), true, trace);
  for (const auto& [thread, stack] : open_slices) {
    PutPacket(ThreadDescriptor(process_id, thread), false, trace);
  }
  for (const auto& [uuid, name] : counter_order) {
    PutPacket(CounterDescriptor(uuid, name), false, trace);
  }
  for (const Pending& entry : pending) {
    PutPacket(EventPacket(entry), false, trace);
  }
  return trace;
}

}
