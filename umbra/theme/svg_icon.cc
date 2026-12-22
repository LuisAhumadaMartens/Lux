#include "umbra/theme/svg_icon.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "svg_attributes.h"
#include "svg_shape.h"
#include "umbra/base/json.h"
#include "umbra/base/xml_character_reference.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr std::string_view kSpace = " \r\t\n";

bool Consume(std::string_view& input, std::string_view prefix) {
  if (!input.starts_with(prefix)) {
    return false;
  }
  input.remove_prefix(prefix.size());
  return true;
}

bool SkipSpace(std::string_view& input) {
  const size_t count = std::min(input.size(), input.find_first_not_of(kSpace));
  input.remove_prefix(count);
  return count != 0;
}

std::string_view TakeName(std::string_view& input) {
  const size_t length = std::min(
      input.find_first_not_of(
          "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:_-."),
      input.size());
  const auto name = input.substr(0, length);
  input.remove_prefix(length);
  return name;
}

absl::Status AppendReference(std::string_view ref, std::string& value) {
  if (const auto point = base::ParseXmlCharacterReference(ref)) {
    base::AppendXmlCharacterUtf8(*point, value);
  } else if (ref == "&amp;") {
    value += '&';
  } else if (ref == "&quot;") {
    value += '"';
  } else if (ref == "&apos;") {
    value += '\'';
  } else if (ref == "&lt;") {
    value += '<';
  } else if (ref == "&gt;") {
    value += '>';
  } else {
    return absl::InvalidArgumentError("invalid XML character reference");
  }
  return absl::OkStatus();
}

absl::StatusOr<std::string> AttributeValue(std::string_view& input) {
  if (input.empty() || (input.front() != '"' && input.front() != '\'')) {
    return absl::InvalidArgumentError("missing quotation mark");
  }
  const char quote = input.front();
  input.remove_prefix(1);
  const size_t end = input.find(quote);
  if (end == std::string_view::npos) {
    return absl::InvalidArgumentError("unclosed attribute");
  }
  auto raw = input.substr(0, end);
  input.remove_prefix(end + 1);
  if (raw.find('<') != std::string_view::npos) {
    return absl::InvalidArgumentError("unexpected '<'");
  }
  std::string value;
  while (!raw.empty()) {
    const size_t prefix = std::min(raw.size(), raw.find('&'));
    value.append(raw.substr(0, prefix));
    raw.remove_prefix(prefix);
    if (raw.empty()) {
      break;
    }
    const size_t stop = raw.find(';');
    if (stop == std::string_view::npos) {
      return absl::InvalidArgumentError("unclosed character reference");
    }
    if (auto status = AppendReference(raw.substr(0, stop + 1), value);
        !status.ok()) {
      return status;
    }
    raw.remove_prefix(stop + 1);
  }
  return value;
}

class ClipGraph {
 public:
  void Add(size_t owner, size_t target) {
    clips_[owner].push_back(target);
    incoming_.try_emplace(owner, 0);
    ++incoming_[target];
  }

  absl::Status CheckCycles() {
    std::vector<size_t> ready;
    for (const auto& [index, count] : incoming_) {
      if (count == 0) {
        ready.push_back(index);
      }
    }
    size_t visited = 0;
    while (!ready.empty()) {
      const size_t index = ready.back();
      ready.pop_back();
      ++visited;
      if (const auto dependencies = clips_.find(index);
          dependencies != clips_.end()) {
        for (const size_t target : dependencies->second) {
          if (--incoming_[target] == 0) {
            ready.push_back(target);
          }
        }
      }
    }
    if (visited != incoming_.size()) {
      return absl::InvalidArgumentError("cyclic clip-path reference");
    }
    return absl::OkStatus();
  }

 private:
  std::map<size_t, std::vector<size_t>> clips_;
  std::map<size_t, size_t> incoming_;
};

class SvgReader {
 public:
  explicit SvgReader(std::string_view source) : input_(source) {}

  absl::StatusOr<SvgIcon> Read() {
    Consume(input_, "\xef\xbb\xbf");
    while (true) {
      SkipSpace(input_);
      if (input_.empty()) {
        break;
      }
      if (auto status = ReadTag(); !status.ok()) {
        return status;
      }
    }
    if (!parents_.empty() || icon_.nodes.empty()) {
      return absl::InvalidArgumentError("missing or unclosed SVG root");
    }
    if (auto status = CheckReferences(); !status.ok()) {
      return status;
    }
    return std::move(icon_);
  }

 private:
  absl::Status ReadTag() {
    if (Consume(input_, "<!--")) {
      const size_t end = input_.find("--");
      if (end == std::string_view::npos ||
          !input_.substr(end).starts_with("-->")) {
        return absl::InvalidArgumentError("invalid SVG comment");
      }
      input_.remove_prefix(end + 3);
      return absl::OkStatus();
    }
    if (Consume(input_, "</")) {
      return Close();
    }
    if (!Consume(input_, "<")) {
      return absl::InvalidArgumentError("text is not allowed in SVG");
    }
    const auto element = TakeName(input_);
    if (element.empty()) {
      return absl::InvalidArgumentError("invalid SVG markup or declaration");
    }
    const std::string_view parent = parents_.empty()
                                        ? std::string_view{}
                                        : icon_.nodes[parents_.back()].element;
    if (!IsSvgChild(parent, element) ||
        (parent.empty() && !icon_.nodes.empty())) {
      return absl::InvalidArgumentError(
          absl::StrCat("unexpected SVG element ", element));
    }
    SvgNode node{.element = std::string(element),
                 .attributes = {},
                 .parent = std::nullopt,
                 .commands = {}};
    if (!parents_.empty()) {
      node.parent = parents_.back();
    }
    while (SkipSpace(input_) && !input_.starts_with('>') &&
           !input_.starts_with("/>")) {
      if (auto status = Attribute(node); !status.ok()) {
        return status;
      }
    }
    const bool empty = Consume(input_, "/>");
    if (!empty && !Consume(input_, ">")) {
      return absl::InvalidArgumentError(
          absl::StrCat("invalid start tag ", element));
    }
    if (auto status = Prepare(node); !status.ok()) {
      return status;
    }
    if (!empty) {
      parents_.push_back(icon_.nodes.size());
    }
    icon_.nodes.push_back(std::move(node));
    return absl::OkStatus();
  }

  absl::Status Attribute(SvgNode& node) {
    const auto name = TakeName(input_);
    SkipSpace(input_);
    if (name.empty() || !Consume(input_, "=")) {
      return absl::InvalidArgumentError(
          absl::StrCat("invalid SVG attribute ", name));
    }
    SkipSpace(input_);
    auto value = AttributeValue(input_);
    if (!value.ok()) {
      return absl::InvalidArgumentError(
          absl::StrCat(name, ": ", value.status().message()));
    }
    if (auto status = CheckSvgAttribute(node.element, name, *value);
        !status.ok()) {
      return status;
    }
    if (!node.attributes.emplace(name, std::move(*value)).second) {
      return absl::InvalidArgumentError(
          absl::StrCat("duplicate SVG attribute ", name));
    }
    return absl::OkStatus();
  }

  absl::Status Close() {
    const auto element = TakeName(input_);
    SkipSpace(input_);
    if (parents_.empty() || icon_.nodes[parents_.back()].element != element ||
        !Consume(input_, ">")) {
      return absl::InvalidArgumentError(
          absl::StrCat("unexpected closing SVG element ", element));
    }
    parents_.pop_back();
    return absl::OkStatus();
  }

  absl::Status Prepare(SvgNode& node) {
    if (node.element == "svg") {
      const auto found = node.attributes.find("viewBox");
      if (found == node.attributes.end()) {
        return absl::InvalidArgumentError("svg requires viewBox");
      }
      const auto box = ParseSvgNumberList(found->second, 4);
      if (!box || box->size() != 4 || (*box)[2] <= 0 || (*box)[3] <= 0) {
        return absl::InvalidArgumentError("invalid viewBox");
      }
      std::ranges::copy(*box, icon_.view_box.begin());
    }
    if (const auto id = node.attributes.find("id");
        id != node.attributes.end() &&
        !ids_.emplace(id->second, icon_.nodes.size()).second) {
      return absl::InvalidArgumentError(
          absl::StrCat("duplicate SVG id ", id->second));
    }
    if (IsSvgShape(node.element)) {
      auto result = NormaliseSvgShape(node.element, node.attributes, remaining_,
                                      source_remaining_);
      if (!result.ok()) {
        return result.status();
      }
      remaining_ -= result->size();
      node.commands = std::move(*result);
    }
    return absl::OkStatus();
  }

  absl::Status CheckReferences() const {
    ClipGraph clips;
    for (size_t i = 0; i < icon_.nodes.size(); ++i) {
      const auto& node = icon_.nodes[i];
      for (const auto& [name, value] : node.attributes) {
        if ((name != "clip-path" && name != "stroke" && name != "fill") ||
            !value.starts_with("url(#")) {
          continue;
        }
        const std::string_view id =
            std::string_view(value).substr(5, value.size() - 6);
        const auto target = ids_.find(id);
        const bool clip = name == "clip-path";
        if (target == ids_.end() ||
            (clip ? icon_.nodes[target->second].element != "clipPath"
                  : !IsSvgGradient(icon_.nodes[target->second].element))) {
          return absl::InvalidArgumentError(
              absl::StrCat("invalid ", name, " reference to ", id));
        }
        if (!clip) {
          continue;
        }
        const size_t owner =
            node.parent && icon_.nodes[*node.parent].element == "clipPath"
                ? *node.parent
                : i;
        if (icon_.nodes[owner].element == "clipPath") {
          clips.Add(owner, target->second);
        }
      }
    }
    return clips.CheckCycles();
  }

  std::string_view input_;
  SvgIcon icon_{};
  std::vector<size_t> parents_;
  std::map<std::string, size_t, std::less<>> ids_;
  size_t remaining_ = kMaxSvgCommands;
  size_t source_remaining_ = kMaxSvgCommands;
};

}

absl::StatusOr<SvgIcon> ReadSvgIcon(std::string_view source) {
  if (source.size() > kMaxTotalBytes) {
    return absl::ResourceExhaustedError("SVG exceeds the theme byte limit");
  }
  if (!base::IsValidUtf8(source) ||
      source.find("\xef\xbf\xbe") != std::string_view::npos ||
      source.find("\xef\xbf\xbf") != std::string_view::npos ||
      std::ranges::any_of(source, [](unsigned char c) {
        return c < 0x20 && c != '\r' && c != '\n' && c != '\t';
      })) {
    return absl::InvalidArgumentError("invalid SVG text encoding");
  }
  return SvgReader(source).Read();
}

}
