#include "ad_timeline_fixture.h"

#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"

namespace umbra::player::conformance {
namespace {

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::string_view Trim(std::string_view text) {
  while (!text.empty() && IsSpace(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && IsSpace(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

struct Record {
  std::string id;
  std::map<std::string, double, std::less<>> fields;
};

bool ParseRecord(std::string_view value, size_t line, Record& record,
                 std::string& error) {
  const std::vector<std::string> words =
      absl::StrSplit(value, absl::ByAnyChar(" \t"), absl::SkipEmpty());
  if (words.empty()) {
    error = absl::StrCat("line ", line, ": a break needs an id");
    return false;
  }
  record.id = words.front();
  for (size_t index = 1; index < words.size(); ++index) {
    const std::string& word = words[index];
    const size_t equals = word.find('=');
    double number = 0.0;
    if (equals == std::string::npos ||
        !absl::SimpleAtod(std::string_view(word).substr(equals + 1), &number) ||
        !std::isfinite(number)) {
      error = absl::StrCat("line ", line, ": '", word,
                           "' is not a field=number pair");
      return false;
    }
    if (!record.fields.emplace(word.substr(0, equals), number).second) {
      error = absl::StrCat("line ", line, ": '", word.substr(0, equals),
                           "' appears twice");
      return false;
    }
  }
  return true;
}

bool TakeFields(Record& record, const std::vector<std::string_view>& required,
                const std::vector<std::string_view>& optional, size_t line,
                std::map<std::string, double, std::less<>>& taken,
                std::string& error) {
  for (const std::string_view name : required) {
    const auto found = record.fields.find(name);
    if (found == record.fields.end()) {
      error = absl::StrCat("line ", line, ": missing ", name);
      return false;
    }
    taken.insert(record.fields.extract(found));
  }
  for (const std::string_view name : optional) {
    const auto found = record.fields.find(name);
    if (found != record.fields.end()) {
      taken.insert(record.fields.extract(found));
    }
  }
  if (!record.fields.empty()) {
    error = absl::StrCat("line ", line, ": unknown field '",
                         record.fields.begin()->first, "'");
    return false;
  }
  return true;
}

class FixtureBuilder {
 public:
  bool Apply(std::string_view key, std::string_view value, size_t line,
             std::string& error) {
    if (key == "scenario") {
      fixture_.name = std::string(value);
    } else if (key == "provenance") {
      fixture_.provenance = std::string(value);
    } else if (key == "model") {
      return SetModel(value, line, error);
    } else if (key == "break") {
      return AddBreak(value, line, error);
    } else if (key == "expect_break") {
      return AddExpectedBreak(value, line, error);
    } else if (key == "expect_seek") {
      return AddExpectedSeek(value, line, error);
    } else {
      error = absl::StrCat("line ", line, ": unknown key '", key, "'");
      return false;
    }
    return true;
  }

  bool Finish(AdTimelineFixture& fixture, std::string& error) {
    if (fixture_.name.empty() || fixture_.provenance.empty() || !has_model_ ||
        fixture_.breaks.empty() || fixture_.expected_breaks.empty()) {
      error =
          "a fixture needs scenario, provenance, model, at least one break "
          "and at least one expect_break";
      return false;
    }
    fixture = std::move(fixture_);
    return true;
  }

 private:
  bool SetModel(std::string_view value, size_t line, std::string& error) {
    if (has_model_) {
      error = absl::StrCat("line ", line, ": the model is already set");
      return false;
    }
    if (value == "stitched") {
      fixture_.model = AdTimelineModel::kStitched;
    } else if (value == "stitched-live") {
      fixture_.model = AdTimelineModel::kStitchedLive;
    } else if (value == "server-guided") {
      fixture_.model = AdTimelineModel::kServerGuided;
    } else if (value == "client-side") {
      fixture_.model = AdTimelineModel::kClientSide;
    } else {
      error = absl::StrCat("line ", line, ": unknown model '", value, "'");
      return false;
    }
    has_model_ = true;
    return true;
  }

  bool AddBreak(std::string_view value, size_t line, std::string& error) {
    if (!has_model_) {
      error = absl::StrCat("line ", line, ": a break needs the model first");
      return false;
    }
    Record record;
    if (!ParseRecord(value, line, record, error)) {
      return false;
    }
    std::map<std::string, double, std::less<>> fields;
    AdTimelineBreak ad_break{.id = record.id, .resume_offset = std::nullopt};
    switch (fixture_.model) {
      case AdTimelineModel::kStitched:
      case AdTimelineModel::kStitchedLive:
        if (!TakeFields(record, {"start", "duration"}, {}, line, fields,
                        error)) {
          return false;
        }
        ad_break.start = fields["start"];
        ad_break.duration = fields["duration"];
        break;
      case AdTimelineModel::kServerGuided:
        if (!TakeFields(record, {"content_start", "duration"},
                        {"resume_offset"}, line, fields, error)) {
          return false;
        }
        ad_break.content_start = fields["content_start"];
        ad_break.duration = fields["duration"];
        if (const auto found = fields.find("resume_offset");
            found != fields.end()) {
          ad_break.resume_offset = found->second;
        }
        break;
      case AdTimelineModel::kClientSide:
        if (!TakeFields(record, {"content_start"}, {}, line, fields, error)) {
          return false;
        }
        ad_break.content_start = fields["content_start"];
        break;
    }
    fixture_.breaks.push_back(std::move(ad_break));
    return true;
  }

  bool AddExpectedBreak(std::string_view value, size_t line,
                        std::string& error) {
    Record record;
    std::map<std::string, double, std::less<>> fields;
    if (!ParseRecord(value, line, record, error) ||
        !TakeFields(record, {"start", "end", "content_start", "content_resume"},
                    {}, line, fields, error)) {
      return false;
    }
    fixture_.expected_breaks.push_back(
        {.id = record.id,
         .start = fields["start"],
         .end = fields["end"],
         .content_start = fields["content_start"],
         .content_resume = fields["content_resume"]});
    return true;
  }

  bool AddExpectedSeek(std::string_view value, size_t line,
                       std::string& error) {
    Record record;
    std::map<std::string, double, std::less<>> fields;
    if (!ParseRecord(absl::StrCat("seek ", value), line, record, error) ||
        !TakeFields(record, {"to", "current", "content"}, {}, line, fields,
                    error)) {
      return false;
    }
    fixture_.expected_seeks.push_back({.target = fields["to"],
                                       .current_time = fields["current"],
                                       .content_time = fields["content"]});
    return true;
  }

  AdTimelineFixture fixture_;
  bool has_model_ = false;
};

}

bool ParseAdTimelineFixture(std::string_view text, AdTimelineFixture& fixture,
                            std::string& error) {
  FixtureBuilder builder;
  size_t line_number = 0;
  while (!text.empty()) {
    const size_t newline = text.find('\n');
    const std::string_view line = Trim(text.substr(0, newline));
    text = newline == std::string_view::npos ? std::string_view()
                                             : text.substr(newline + 1);
    ++line_number;
    if (line.empty()) {
      continue;
    }
    const size_t colon = line.find(':');
    if (colon == std::string_view::npos) {
      error = absl::StrCat("line ", line_number, ": expected 'key: value'");
      return false;
    }
    if (!builder.Apply(Trim(line.substr(0, colon)),
                       Trim(line.substr(colon + 1)), line_number, error)) {
      return false;
    }
  }
  return builder.Finish(fixture, error);
}

}
