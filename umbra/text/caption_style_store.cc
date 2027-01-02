#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/text/caption_style.h"

namespace umbra::text {
namespace {

CaptionStyleDiagnostic Refusal(std::string_view rule, std::string message) {
  return {.severity = CaptionStyleSeverity::kError,
          .rule = std::string(rule),
          .member = "/id",
          .message = std::move(message)};
}

}

CaptionStyleStore::CaptionStyleStore() {
  CaptionStyleParse parsed = ParseCaptionStyle(BundledCaptionStyleJson());
  CaptionStyle bundled = std::move(parsed.style).value_or(CaptionStyle{});
  bundled.id = std::string(kBundledCaptionStyleId);
  bundled_ = std::make_unique<const CaptionStyle>(std::move(bundled));
  CaptionStyleParse soft = ParseCaptionStyle(SoftCaptionStyleJson());
  if (soft.style.has_value()) {
    soft.style->id = std::string(kSoftCaptionStyleId);
    built_.push_back(
        std::make_unique<const CaptionStyle>(std::move(*soft.style)));
  }
}

const CaptionStyle* CaptionStyleStore::FindBuilt(std::string_view id) const {
  if (id == bundled_->id) {
    return bundled_.get();
  }
  const auto found = std::ranges::find(
      built_, id, [](const auto& style) -> const auto& { return style->id; });
  return found == built_.end() ? nullptr : found->get();
}

CaptionStyleStore::~CaptionStyleStore() = default;

CaptionStyleReport CaptionStyleStore::Register(std::string_view json) {
  CaptionStyleParse parsed = ParseCaptionStyle(json);
  CaptionStyleReport report{.registered = false,
                            .id = {},
                            .diagnostics = std::move(parsed.diagnostics)};
  if (!parsed.style.has_value()) {
    return report;
  }
  report.id = parsed.style->id;
  if (FindBuilt(report.id) != nullptr) {
    report.diagnostics.push_back(
        Refusal("caption_style.registry.bundled",
                "The identifier belongs to a caption style of the build."));
    return report;
  }
  const auto existing = std::ranges::find(
      registered_, report.id,
      [](const auto& style) -> const auto& { return style->id; });
  auto style = std::make_unique<const CaptionStyle>(std::move(*parsed.style));
  if (existing != registered_.end()) {
    *existing = std::move(style);
  } else if (registered_.size() >= kCaptionStyleMaxRegistered) {
    report.diagnostics.push_back(
        Refusal("caption_style.registry.full",
                "A player holds at most 64 registered caption styles."));
    return report;
  } else {
    registered_.push_back(std::move(style));
  }
  report.registered = true;
  return report;
}

CaptionStyleSelection CaptionStyleStore::Select(std::string_view id) const {
  if (id.empty()) {
    return {.style = nullptr, .unknown = false};
  }
  if (const CaptionStyle* built = FindBuilt(id); built != nullptr) {
    return {.style = built, .unknown = false};
  }
  const auto found = std::ranges::find(
      registered_, id,
      [](const auto& style) -> const auto& { return style->id; });
  if (found == registered_.end()) {
    return {.style = nullptr, .unknown = true};
  }
  return {.style = found->get(), .unknown = false};
}

std::vector<const CaptionStyle*> CaptionStyleStore::List() const {
  std::vector<const CaptionStyle*> styles;
  styles.reserve(registered_.size() + built_.size() + 1);
  styles.push_back(bundled_.get());
  for (const auto& style : built_) {
    styles.push_back(style.get());
  }
  for (const auto& style : registered_) {
    styles.push_back(style.get());
  }
  return styles;
}

}
