#include "umbra/observability/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/base/thread_annotations.h"
#include "umbra/base/lock.h"
#include "umbra/base/url_redactor.h"
#include "umbra/observability/category.h"

namespace umbra::observability {
namespace {

struct Output {
  std::shared_ptr<Sink> sink;
  LogFilter filter;
};

struct Config {
  base::Lock output_lock;
  std::vector<const Output*> outputs ABSL_GUARDED_BY(output_lock);
  base::Lock lock;
  std::shared_ptr<Sink> sink ABSL_GUARDED_BY(lock);
  std::shared_ptr<const base::UrlRedactor> redactor ABSL_GUARDED_BY(lock);
  LogFilter process_filter ABSL_GUARDED_BY(lock);
};

Config& GetConfig() {
  static Config config;
  return config;
}

bool& Delivering() {
  thread_local bool delivering = false;
  return delivering;
}

void ApplyGate(Config& config) ABSL_EXCLUSIVE_LOCKS_REQUIRED(config.output_lock)
    ABSL_EXCLUSIVE_LOCKS_REQUIRED(config.lock) {
  LogFilter gate = config.process_filter;
  if (!config.sink && !config.outputs.empty()) {
    gate = {.level = Level::kError, .categories = 0};
    for (const Output* output : config.outputs) {
      gate.level = std::min(gate.level, output->filter.level);
      gate.categories |= output->filter.categories;
    }
  }
  internal::LogState().store(
      internal::PackLogState(gate.level, gate.categories),
      std::memory_order_relaxed);
}

void DeliverToOutput(Config& config, const LogRecord& record) {
  const base::AutoLock lock(config.output_lock);
  for (const Output* attached : std::views::reverse(config.outputs)) {
    const Output& output = *attached;
    if (record.level >= output.filter.level &&
        (output.filter.categories & CategoryBit(record.category)) != 0) {
      Delivering() = true;
      output.sink->Write(record);
      Delivering() = false;
      return;
    }
  }
}

std::uint32_t CurrentThread() {
  static std::atomic<std::uint32_t> next_thread{0};
  thread_local const std::uint32_t id =
      next_thread.fetch_add(1, std::memory_order_relaxed) + 1;
  return id;
}

}

namespace internal {

bool IsLowerSnakeCase(std::string_view name) {
  if (name.empty() || name.front() < 'a' || name.front() > 'z' ||
      name.back() == '_') {
    return false;
  }
  char previous = 0;
  for (const char ch : name) {
    const bool valid =
        (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
    if (!valid || (ch == '_' && previous == '_')) {
      return false;
    }
    previous = ch;
  }
  return true;
}

std::int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool EveryMs(std::atomic<std::int64_t>& last_ms, std::int64_t interval_ms) {
  const std::int64_t now = NowMs();
  std::int64_t last = last_ms.load(std::memory_order_relaxed);
  while (last == kNeverLoggedMs || now - last >= interval_ms) {
    if (last_ms.compare_exchange_weak(last, now, std::memory_order_relaxed)) {
      return true;
    }
  }
  return false;
}

void Emit(Category category, Level level, const std::string& message,
          std::vector<LogField> fields) {
  static std::atomic<std::uint64_t> next_sequence{0};
  if (Delivering()) {
    return;
  }
  Config& config = GetConfig();
  std::shared_ptr<Sink> sink;
  std::shared_ptr<const base::UrlRedactor> redactor;
  {
    const base::AutoLock lock(config.lock);
    sink = config.sink;
    redactor = config.redactor;
  }
  if (!sink) {
    const base::AutoLock lock(config.output_lock);
    if (config.outputs.empty()) {
      return;
    }
  }
  static const base::UrlRedactor kDefaultRedactor;
  const base::UrlRedactor& active = redactor ? *redactor : kDefaultRedactor;
  LogRecord record{
      .category = category,
      .level = level,
      .message = active.RedactText(message),
      .fields = {},
      .sequence = next_sequence.fetch_add(1, std::memory_order_relaxed),
      .thread = CurrentThread()};
  record.fields.reserve(fields.size());
  for (LogField& field : fields) {
    FieldValue value = std::move(field.value);
    if (const auto* text = std::get_if<std::string>(&value)) {
      value = active.RedactField(field.name, *text);
    }
    std::string name = IsLowerSnakeCase(field.name)
                           ? std::move(field.name)
                           : std::string("invalid_field_name");
    record.fields.push_back({std::move(name), std::move(value)});
  }
  if (sink) {
    sink->Write(record);
    return;
  }
  DeliverToOutput(config, record);
}

}

void SetLogLevel(Level level) {
  Config& config = GetConfig();
  const base::AutoLock output_lock(config.output_lock);
  const base::AutoLock lock(config.lock);
  config.process_filter.level = level;
  ApplyGate(config);
}

void SetLogCategoryMask(std::uint32_t mask) {
  Config& config = GetConfig();
  const base::AutoLock output_lock(config.output_lock);
  const base::AutoLock lock(config.lock);
  config.process_filter.categories = mask & kAllCategories;
  ApplyGate(config);
}

Level GetLogLevel() {
  return static_cast<Level>(
      internal::LogState().load(std::memory_order_relaxed) >> 16);
}

std::uint32_t GetLogCategoryMask() {
  return internal::LogState().load(std::memory_order_relaxed) & kAllCategories;
}

void SetSink(std::shared_ptr<Sink> sink) {
  Config& config = GetConfig();
  const base::AutoLock output_lock(config.output_lock);
  const base::AutoLock lock(config.lock);
  config.sink = std::move(sink);
  ApplyGate(config);
}

void SetRedactor(std::shared_ptr<const base::UrlRedactor> redactor) {
  Config& config = GetConfig();
  const base::AutoLock lock(config.lock);
  config.redactor = std::move(redactor);
}

struct ScopedLogOutput::Attachment {
  Output output;
};

ScopedLogOutput::ScopedLogOutput(std::shared_ptr<Sink> output, LogFilter filter)
    : attachment_(std::make_unique<Attachment>(
          Attachment{{.sink = std::move(output), .filter = filter}})) {
  Config& config = GetConfig();
  const base::AutoLock output_lock(config.output_lock);
  const base::AutoLock lock(config.lock);
  config.outputs.push_back(&attachment_->output);
  ApplyGate(config);
}

ScopedLogOutput::~ScopedLogOutput() {
  Config& config = GetConfig();
  const base::AutoLock output_lock(config.output_lock);
  const base::AutoLock lock(config.lock);
  config.outputs.erase(std::ranges::find(config.outputs, &attachment_->output));
  ApplyGate(config);
}

void ScopedLogOutput::SetFilter(LogFilter filter) {
  Config& config = GetConfig();
  const base::AutoLock output_lock(config.output_lock);
  const base::AutoLock lock(config.lock);
  attachment_->output.filter = filter;
  ApplyGate(config);
}

}
