#include "umbra/observability/port_sink.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "penumbra/interface/callback_dispatcher.h"
#include "penumbra/interface/log_sink.h"
#include "penumbra/interface/port_types.h"
#include "umbra/observability/category.h"
#include "umbra/observability/log.h"

namespace umbra::observability {
namespace {

penumbra::LogLevel ToPortLevel(Level level) {
  switch (level) {
    case Level::kVerbose:
      return penumbra::LogLevel::kVerbose;
    case Level::kDebug:
      return penumbra::LogLevel::kDebug;
    case Level::kInfo:
      return penumbra::LogLevel::kInfo;
    case Level::kWarning:
      return penumbra::LogLevel::kWarning;
    case Level::kError:
      return penumbra::LogLevel::kError;
  }
  return penumbra::LogLevel::kError;
}

void AppendEscapedLineBreaks(std::string_view value, std::string& text) {
  for (const char ch : value) {
    if (ch == '\n') {
      text += "\\n";
    } else if (ch == '\r') {
      text += "\\r";
    } else {
      text += ch;
    }
  }
}

void AppendEscapedFieldValue(std::string_view value, std::string& text) {
  for (const char ch : value) {
    if (ch == '\n') {
      text += "\\n";
    } else if (ch == '\r') {
      text += "\\r";
    } else {
      if (ch == '"' || ch == '\\') {
        text += '\\';
      }
      text += ch;
    }
  }
}

void AppendStringValue(std::string_view value, std::string& text) {
  const bool quote =
      value.empty() || value.find_first_of(" \t\r\n\"=") != std::string::npos;
  if (quote) {
    text += '"';
    AppendEscapedFieldValue(value, text);
    text += '"';
  } else {
    text += value;
  }
}

void AppendValue(const FieldValue& value, std::string& text) {
  std::visit(
      [&text](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, bool>) {
          text += item ? "true" : "false";
        } else if constexpr (std::is_same_v<T, std::string>) {
          AppendStringValue(item, text);
        } else {
          text += std::to_string(item);
        }
      },
      value);
}

void Deliver(const std::weak_ptr<penumbra::LogSink>& port,
             penumbra::LogLevel level, const std::string& line,
             std::atomic<std::uint64_t>& rejected) {
  const std::shared_ptr<penumbra::LogSink> sink = port.lock();
  if (sink == nullptr || !sink->Log(level, line).ok()) {
    rejected.fetch_add(1, std::memory_order_relaxed);
  }
}

}

std::string FormatRecord(const LogRecord& record) {
  std::string text = "[";
  text += CategoryName(record.category);
  text += "] ";
  AppendEscapedLineBreaks(record.message, text);
  for (const LogField& field : record.fields) {
    text += ' ';
    text += field.name;
    text += '=';
    AppendValue(field.value, text);
  }
  return text;
}

void PortSink::Write(const LogRecord& record) {
  const penumbra::LogLevel level = ToPortLevel(record.level);
  std::string line = FormatRecord(record);
  if (control_ == nullptr || !penumbra::CallbackScope::IsActive()) {
    Deliver(port_, level, line, *rejected_);
    return;
  }
  const absl::Status posted = control_->PostTask(
      [port = port_, level, line = std::move(line), rejected = rejected_,
       alive = std::weak_ptr<const bool>(alive_)] {
        if (alive.expired()) {
          rejected->fetch_add(1, std::memory_order_relaxed);
          return;
        }
        Deliver(port, level, line, *rejected);
      },
      absl::ZeroDuration());
  if (!posted.ok()) {
    rejected_->fetch_add(1, std::memory_order_relaxed);
  }
}

}
