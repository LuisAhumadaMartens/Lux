#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <map>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/player/text_track.h"
#include "umbra/player/webvtt_parser.h"

namespace umbra::player {
namespace {

constexpr std::string_view kDirectory = LUX_WEBVTT_CUE_TEXT_DIR;
constexpr std::string_view kExpectations = LUX_WEBVTT_CUE_TEXT_EXPECTATIONS;
constexpr std::array<std::string_view, 5> kFiles = {
    "entities.dat", "tags.dat", "text.dat", "timestamps.dat",
    "tree-building.dat"};

struct Node {
  std::string element;
  std::string text;
  std::string timestamp;
  std::map<std::string, std::string> attributes;
  std::vector<Node> children;
};

struct Case {
  std::string id;
  std::string data;
  std::string input;
  Node fragment;
};

struct ProjectedRun {
  std::string text;
  std::string voice;
  std::string language;
  std::vector<std::string> classes;
  double timestamp = 0.0;
  bool has_timestamp = false;
  bool bold = false;
  bool italic = false;
  bool underline = false;

  bool operator==(const ProjectedRun&) const = default;
};

void PrintTo(const ProjectedRun& run, std::ostream* output) {
  *output << "{text=\"" << run.text << "\" voice=\"" << run.voice
          << "\" language=\"" << run.language
          << "\" classes=" << testing::PrintToString(run.classes)
          << " bold/italic/underline=" << run.bold << run.italic
          << run.underline << " timestamp="
          << (run.has_timestamp ? testing::PrintToString(run.timestamp)
                                : "none")
          << "}";
}

struct Projection {
  std::vector<ProjectedRun> runs;
  std::string annotation;
  double timestamp = 0.0;
  bool has_timestamp = false;
  bool pending_timestamp = false;
  bool loses_structure = false;
};

struct Entry {
  std::string table;
  std::map<std::string, std::string> values;
};

std::vector<std::string> ReadLines(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << path;
  std::vector<std::string> lines;
  for (std::string line; std::getline(file, line);) {
    lines.push_back(line);
  }
  return lines;
}

uint32_t Number(std::string_view digits, uint32_t base) {
  constexpr std::string_view kDigits = "0123456789ABCDEF";
  uint32_t value = 0;
  for (const char digit : digits) {
    const size_t found = kDigits.substr(0, base).find(digit);
    EXPECT_NE(found, std::string_view::npos) << digits;
    value = (value * base) + static_cast<uint32_t>(found);
  }
  return value;
}

void AppendUtf8(std::string& output, uint32_t codepoint) {
  if (codepoint < 0x80) {
    output.push_back(static_cast<char>(codepoint));
    return;
  }
  if (codepoint < 0x800) {
    output.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
  } else {
    output.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
    output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
  }
  output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
}

std::string Unescape(std::string_view value) {
  std::string output;
  for (size_t index = 0; index < value.size(); ++index) {
    if (value[index] != '\\') {
      output.push_back(value[index]);
      continue;
    }
    const char kind = value.at(++index);
    if (kind == 'n') {
      output.push_back('\n');
    } else if (kind == 't') {
      output.push_back('\t');
    } else {
      EXPECT_TRUE(kind == 'x' || kind == 'u') << value;
      const size_t length = kind == 'x' ? 2 : 4;
      AppendUtf8(output, Number(value.substr(index + 1, length), 16));
      index += length;
    }
  }
  return output;
}

void AddFragmentLine(std::string_view line, Node& root) {
  ASSERT_TRUE(line.starts_with("| ")) << line;
  line.remove_prefix(2);
  const size_t indent = line.find_first_not_of(' ');
  ASSERT_NE(indent, std::string_view::npos);
  line.remove_prefix(indent);
  Node* parent = &root;
  for (size_t level = 0; level < indent / 2; ++level) {
    ASSERT_FALSE(parent->children.empty()) << line;
    parent = &parent->children.back();
  }
  if (line.starts_with("<?timestamp ")) {
    Node node;
    node.timestamp = std::string(line.substr(12, line.size() - 13));
    parent->children.push_back(node);
  } else if (line.starts_with('<')) {
    Node node;
    node.element = std::string(line.substr(1, line.size() - 2));
    parent->children.push_back(node);
  } else if (line.starts_with('"')) {
    Node node;
    node.text = Unescape(line.substr(1, line.size() - 2));
    parent->children.push_back(node);
  } else {
    const size_t equals = line.find('=');
    ASSERT_NE(equals, std::string_view::npos) << line;
    parent->attributes[std::string(line.substr(0, equals))] =
        Unescape(line.substr(equals + 2, line.size() - equals - 3));
  }
}

std::vector<Case> ReadCases(std::string_view name) {
  const std::vector<std::string> lines =
      ReadLines(std::string(kDirectory) + "/" + std::string(name));
  std::vector<Case> cases;
  std::string section;
  for (const std::string& line : lines) {
    if (line.starts_with('#')) {
      section = line;
      if (section == "#data") {
        Case next;
        next.id = std::string(name) + ":" + std::to_string(cases.size() + 1);
        cases.push_back(next);
      }
    } else if (line.empty()) {
      section.clear();
    } else if (section == "#data") {
      cases.back().data += line;
      cases.back().input += Unescape(line) + "\n";
    } else if (section == "#document-fragment") {
      AddFragmentLine(line, cases.back().fragment);
    }
  }
  return cases;
}

double Seconds(std::string_view timestamp) {
  const size_t first = timestamp.find(':');
  const auto field = [timestamp](size_t offset, size_t length) {
    return Number(timestamp.substr(offset, length), 10);
  };
  const uint32_t milliseconds =
      (((((field(0, first) * 60) + field(first + 1, 2)) * 60) +
        field(first + 4, 2)) *
       1000) +
      field(first + 7, 3);
  return milliseconds / 1000.0;
}

bool HasText(const Node& node) {
  return !node.text.empty() || std::ranges::any_of(node.children, HasText);
}

void Project(const Node& node, ProjectedRun state, bool annotation,
             Projection& projection) {
  if (!node.timestamp.empty()) {
    projection.timestamp = Seconds(node.timestamp);
    projection.has_timestamp = true;
    projection.pending_timestamp = true;
    return;
  }
  if (!node.text.empty()) {
    projection.pending_timestamp = false;
    if (annotation) {
      projection.annotation += node.text;
      return;
    }
    state.text = node.text;
    state.timestamp = projection.timestamp;
    state.has_timestamp = projection.has_timestamp;
    projection.runs.push_back(state);
    return;
  }
  const auto attribute = [&node](const std::string& name) {
    const auto found = node.attributes.find(name);
    return found == node.attributes.end() ? std::string() : found->second;
  };
  const std::string classes = attribute("class");
  for (size_t begin = 0; begin < classes.size();) {
    const size_t end = std::min(classes.find(' ', begin), classes.size());
    state.classes.push_back(classes.substr(begin, end - begin));
    begin = end + 1;
  }
  if (node.element == "span") {
    if (!attribute("title").empty()) {
      state.voice = attribute("title");
    }
    if (!attribute("lang").empty()) {
      state.language = attribute("lang");
    }
    if (classes.empty() && attribute("title").empty() &&
        attribute("lang").empty()) {
      projection.loses_structure = true;
    }
  }
  state.bold = state.bold || node.element == "b";
  state.italic = state.italic || node.element == "i";
  state.underline = state.underline || node.element == "u";
  annotation = annotation || node.element == "rt";
  if (!node.element.empty() && (!HasText(node) || node.element == "ruby")) {
    projection.loses_structure = true;
  }
  for (const Node& child : node.children) {
    Project(child, state, annotation, projection);
  }
}

std::vector<ProjectedRun> Runs(const TextCue& cue) {
  std::vector<ProjectedRun> runs;
  runs.reserve(cue.runs.size());
  for (const StyledTextRun& run : cue.runs) {
    runs.push_back({.text = run.text,
                    .voice = run.voice,
                    .language = run.language,
                    .classes = run.classes,
                    .timestamp = run.timestamp,
                    .has_timestamp = run.has_timestamp,
                    .bold = run.bold,
                    .italic = run.italic,
                    .underline = run.underline});
  }
  return runs;
}

std::vector<Entry> ReadExpectations() {
  std::vector<Entry> entries;
  for (const std::string& line : ReadLines(std::string(kExpectations))) {
    if (line.starts_with("[[")) {
      entries.push_back(
          {.table = line.substr(2, line.size() - 4), .values = {}});
      continue;
    }
    const size_t equals = line.find(" = ");
    if (entries.empty() || equals == std::string::npos) {
      continue;
    }
    std::string value = line.substr(equals + 3);
    if (value.starts_with('"') || value.starts_with('\'')) {
      value = value.substr(1, value.size() - 2);
    }
    entries.back().values[line.substr(0, equals)] = value;
  }
  return entries;
}

TEST(WebVttWptCueTextTest, CorpusMatchesOrCarriesAReason) {
  std::map<std::string, Entry> recorded;
  std::map<std::string, std::string> counts;
  for (const Entry& entry : ReadExpectations()) {
    if (entry.table == "file") {
      counts[entry.values.at("name")] = entry.values.at("cases");
    } else {
      EXPECT_FALSE(entry.values.at("reason").empty());
      EXPECT_TRUE(recorded.emplace(entry.values.at("case"), entry).second)
          << entry.values.at("case");
    }
  }

  size_t accounted = 0;
  for (const std::string_view name : kFiles) {
    const std::vector<Case> cases = ReadCases(name);
    EXPECT_EQ(std::to_string(cases.size()), counts[std::string(name)]) << name;
    for (const Case& test_case : cases) {
      SCOPED_TRACE(test_case.id + " " + test_case.data);
      const auto found = recorded.find(test_case.id);
      const std::string table =
          found == recorded.end() ? std::string() : found->second.table;
      if (found != recorded.end()) {
        EXPECT_EQ(found->second.values.at("data"), test_case.data);
        ++accounted;
      }

      const WebVttResult result = WebVttParser::Parse(
          "WEBVTT\n\n00:00.000 --> 00:01.000\n" + test_case.input);
      ASSERT_EQ(result.cues.size(), 1U);
      Projection expected;
      Project(test_case.fragment, ProjectedRun(), false, expected);
      const bool matches =
          Runs(result.cues[0]) == expected.runs &&
          result.cues[0].ruby_annotation == expected.annotation;
      if (table == "excluded") {
        EXPECT_FALSE(matches) << "the exclusion is out of date";
        continue;
      }
      EXPECT_EQ(Runs(result.cues[0]), expected.runs);
      EXPECT_EQ(result.cues[0].ruby_annotation, expected.annotation);
      EXPECT_EQ(table == "projected",
                expected.loses_structure || expected.pending_timestamp)
          << "record why the cue model cannot hold this upstream tree";
    }
  }
  EXPECT_EQ(accounted, recorded.size()) << "an entry names no upstream case";
}

}
}
