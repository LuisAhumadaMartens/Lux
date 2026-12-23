#include "umbra/theme/svg_icon.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <ios>
#include <iterator>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>

#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "umbra/base/json.h"

namespace umbra::theme {
namespace {

std::string Icon(std::string_view children) {
  return absl::StrCat("<svg viewBox='0 0 24 24'>", children, "</svg>");
}

std::string Path(std::string_view data) {
  return absl::StrCat("<path d='", data, "'/>");
}

std::string ReadFile(const char* path) {
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << path;
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

void WriteCommand(const SvgCommand& command, std::ostream& out) {
  switch (command.op) {
    case SvgOp::kClose:
      out << " Z";
      return;
    case SvgOp::kCubic:
      out << " C " << command.control1.x << ' ' << command.control1.y << ' '
          << command.control2.x << ' ' << command.control2.y;
      break;
    case SvgOp::kMove:
      out << " M";
      break;
    case SvgOp::kLine:
      out << " L";
      break;
  }
  out << ' ' << command.end.x << ' ' << command.end.y;
}

TEST(SvgIconTest, EveryDesignIconMatchesTheNormalisedGolden) {
  const auto catalogue = base::ParseJson(ReadFile(LUX_ICON_CATALOGUE), {});
  ASSERT_TRUE(catalogue.ok()) << catalogue.status();
  const auto* icons = catalogue->Find("icons");
  ASSERT_NE(icons, nullptr);
  const auto* entries = std::get_if<base::JsonValue::Array>(&icons->value);
  ASSERT_NE(entries, nullptr);
  ASSERT_FALSE(entries->empty());
  std::ostringstream actual;
  for (const auto& entry : *entries) {
    const auto* name_member = entry.Find("name");
    const auto* path_member = entry.Find("path");
    ASSERT_NE(name_member, nullptr);
    ASSERT_NE(path_member, nullptr);
    const auto* name = std::get_if<std::string>(&name_member->value);
    const auto* data = std::get_if<std::string>(&path_member->value);
    ASSERT_NE(name, nullptr);
    ASSERT_NE(data, nullptr);
    const auto icon = ReadSvgIcon(Icon(Path(*data)));
    ASSERT_TRUE(icon.ok()) << *name << ": " << icon.status();
    ASSERT_EQ(icon->nodes.size(), 2U);
    actual << *name;
    for (const auto& command : icon->nodes.back().commands) {
      WriteCommand(command, actual);
    }
    actual << '\n';
  }
  EXPECT_EQ(actual.str(), ReadFile(LUX_ICON_GOLDEN));
}

void ExpectDiagnostic(std::string_view fragment, std::string_view name) {
  const auto icon = ReadSvgIcon(Icon(fragment));
  ASSERT_FALSE(icon.ok()) << fragment;
  EXPECT_NE(icon.status().message().find(name), std::string_view::npos)
      << icon.status() << " for " << fragment;
}

TEST(SvgIconTest, UnsupportedElementsAreNamedInTheDiagnostic) {
  for (const std::string_view tag :
       {"text", "tspan", "image", "filter", "mask", "pattern", "style",
        "script", "animate", "animateMotion", "animateTransform", "set", "a",
        "use", "foreignObject"}) {
    SCOPED_TRACE(tag);
    ExpectDiagnostic(absl::StrCat("<", tag, "/>"), tag);
  }
}

TEST(SvgIconTest, UnsupportedAttributesAndPaintAreNamedInTheDiagnostic) {
  for (const std::string_view name :
       {"style", "href", "xlink:href", "onclick", "filter", "mask", "class"}) {
    SCOPED_TRACE(name);
    ExpectDiagnostic(absl::StrCat("<path d='M0 0' ", name, "='x'/>"), name);
  }
  ExpectDiagnostic("<path d='M0 0' style='fill:red'/>", "style");
  ExpectDiagnostic("<path d='M0 0' fill='#fff'/>", "fill");
  ExpectDiagnostic("<path d='M0 0' fill='&#35;fff'/>", "fill");
  ExpectDiagnostic("<path d='M0 0' stroke='url(other.svg#ink)'/>", "stroke");
  ExpectDiagnostic(
      "<defs><linearGradient><stop stop-color='red'/>"
      "</linearGradient></defs>",
      "stop-color");
}

TEST(SvgIconTest, KeepsPartsGroupsPaintStrokeAndForwardReferences) {
  const auto icon = ReadSvgIcon(Icon(
      "<g fill-rule='evenodd'><path id='needle' d='M0 0l1 1' "
      "data-token='color.accent' fill='current&#67;olor' "
      "stroke='url(#ink)' stroke-width='2' stroke-linecap='round' "
      "stroke-linejoin='bevel' stroke-miterlimit='4' stroke-dasharray='2,1' "
      "stroke-dashoffset='-1' clip-path='url(#frame)'/></g>"
      "<defs><linearGradient id='ink'><stop offset='0' "
      "data-token='color.accent'/>"
      "<stop offset='100%' stop-color='currentColor'/></linearGradient>"
      "<radialGradient id='halo'><stop offset='1' stop-color='currentColor'/>"
      "</radialGradient><clipPath id='frame'><circle r='3'/></clipPath></defs>"
      "<line x2='3' fill='none' stroke='url(#halo)'/>"));
  ASSERT_TRUE(icon.ok()) << icon.status();
  EXPECT_EQ(icon->view_box, (std::array<double, 4>{0, 0, 24, 24}));
  ASSERT_GE(icon->nodes.size(), 3U);
  const auto& part = icon->nodes[2];
  EXPECT_EQ(part.parent, 1U);
  EXPECT_EQ(part.element, "path");
  EXPECT_EQ(part.attributes.at("fill"), "currentColor");
  EXPECT_EQ(part.attributes.at("data-token"), "color.accent");
  EXPECT_EQ(part.attributes.at("id"), "needle");
  ASSERT_EQ(part.commands.size(), 2U);
  EXPECT_EQ(part.commands.back().end.x, 1);
}

TEST(SvgIconTest, EnforcesReferenceTypeAndUniqueIds) {
  for (const std::string_view body :
       {"<circle id='p' r='1'/><path d='M0 0' fill='url(#p)'/>",
        "<path d='M0 0' fill='url(#absent)'/>",
        "<defs><linearGradient id='ink'/></defs><g clip-path='url(#ink)'/>",
        "<g id='dup'/><circle id='dup' r='1'/>"}) {
    EXPECT_FALSE(ReadSvgIcon(Icon(body)).ok()) << body;
  }
}

TEST(SvgIconTest, RejectsRecursiveClippingAndAcceptsSharedClipGeometry) {
  ExpectDiagnostic(
      "<defs><clipPath id='a' clip-path='url(#a)'>"
      "<rect width='1' height='1'/></clipPath></defs>",
      "clip");
  const std::string chain =
      "<clipPath id='a'><path d='M0 0' clip-path='url(#b)'/></clipPath>";
  const auto cycle =
      Icon(absl::StrCat("<defs>", chain,
                        "<clipPath id='b'><circle r='1' clip-path='url(#a)'/>"
                        "</clipPath></defs>"));
  EXPECT_FALSE(ReadSvgIcon(cycle).ok());
  const auto acyclic = ReadSvgIcon(Icon(absl::StrCat(
      "<defs>", chain,
      "<clipPath id='b' clip-path='url(#c)'><circle r='1'/></clipPath>"
      "<clipPath id='c'><rect width='4' height='4'/></clipPath>"
      "<clipPath id='d'><rect width='2' height='2' clip-path='url(#c)'/>"
      "</clipPath></defs><g clip-path='url(#a)'><circle r='2' "
      "clip-path='url(#d)'/></g>")));
  EXPECT_TRUE(acyclic.ok()) << acyclic.status();
}

TEST(SvgIconTest, RejectsMalformedXmlAndInvalidViewBoxes) {
  for (const std::string_view input :
       {"<svg/>", "<svg viewBox='0 0 0 1'/>", "<svg viewBox='0 0 -1 1'/>",
        "<svg viewBox='0 0 1e999 1'/>", "<svg viewBox='0 0 2 2 2'/>",
        "<svg viewBox='0 0 1 1' viewBox='0 0 1 1'/>",
        "<svg viewBox='0 0 1 1'><g></svg>",
        "<svg viewBox='0 0 1 1'/><svg viewBox='0 0 1 1'/>",
        "<!DOCTYPE svg><svg viewBox='0 0 1 1'/>",
        "<svg viewBox='0 0 1 1'>visible text</svg>",
        "<svg viewBox='0 0 1 1'><circle r='&unknown;'/></svg>"}) {
    EXPECT_FALSE(ReadSvgIcon(input).ok()) << input;
  }
}

TEST(SvgIconTest, NormalisesEachBasicShape) {
  const auto icon = ReadSvgIcon(
      Icon("<rect x='1' y='2' width='6' height='4'/>"
           "<rect width='6' height='4' rx='1'/>"
           "<circle cx='2' cy='3' r='1'/><ellipse cx='4' cy='2' rx='2' ry='1'/>"
           "<line x1='-1' y1='-2' x2='4' y2='5'/>"
           "<polyline points='0,0 2,4 4,0'/><polygon points='0,0 2,4 4,0'/>"));
  ASSERT_TRUE(icon.ok()) << icon.status();
  ASSERT_EQ(icon->nodes.size(), 8U);
  for (size_t index = 1; index < icon->nodes.size(); ++index) {
    const auto& commands = icon->nodes[index].commands;
    ASSERT_FALSE(commands.empty()) << index;
    EXPECT_EQ(commands.front().op, SvgOp::kMove) << index;
    if (index != 5 && index != 6) {
      EXPECT_EQ(commands.back().op, SvgOp::kClose) << index;
    }
  }
  const auto& line = icon->nodes[5].commands;
  ASSERT_EQ(line.size(), 2U);
  EXPECT_DOUBLE_EQ(line.front().end.x, -1);
  EXPECT_DOUBLE_EQ(line.front().end.y, -2);
  EXPECT_DOUBLE_EQ(line.back().end.x, 4);
  EXPECT_DOUBLE_EQ(line.back().end.y, 5);
  EXPECT_EQ(icon->nodes[6].commands.size(), 3U);
  EXPECT_EQ(icon->nodes[7].commands.size(), 4U);
}

TEST(SvgIconTest, ValidatesShapeLengthsAndCoordinateLists) {
  ExpectDiagnostic("<rect width='-1' height='2'/>", "width");
  ExpectDiagnostic("<ellipse rx='2' ry='-1'/>", "ry");
  ExpectDiagnostic("<circle r='1e999'/>", "r");
  ExpectDiagnostic("<polyline points='1,2,3'/>", "points");
  ExpectDiagnostic("<polygon points='0 0,1 1,'/>", "points");
  const auto icon =
      ReadSvgIcon(Icon("<rect width='0' height='2'/><circle r='0'/>"
                       "<rect x='5' y='2' width='6' height='4' ry='20'/>"));
  ASSERT_TRUE(icon.ok()) << icon.status();
  ASSERT_EQ(icon->nodes.size(), 4U);
  EXPECT_TRUE(icon->nodes[1].commands.empty());
  EXPECT_TRUE(icon->nodes[2].commands.empty());
  ASSERT_FALSE(icon->nodes[3].commands.empty());
  EXPECT_DOUBLE_EQ(icon->nodes[3].commands.front().end.x, 8);
  EXPECT_DOUBLE_EQ(icon->nodes[3].commands.front().end.y, 2);
}

SvgPoint SampleCubic(SvgPoint start, const SvgCommand& command, double t) {
  const double u = 1.0 - t;
  const auto coordinate = [u, t](double p0, double p1, double p2, double p3) {
    return (u * u * u * p0) + (3 * u * u * t * p1) + (3 * u * t * t * p2) +
           (t * t * t * p3);
  };
  return {.x = coordinate(start.x, command.control1.x, command.control2.x,
                          command.end.x),
          .y = coordinate(start.y, command.control1.y, command.control2.y,
                          command.end.y)};
}

TEST(SvgIconTest, RelativeQuadraticsAndSmoothReflectionsMatchTheSourceCurve) {
  const auto icon = ReadSvgIcon(Icon(Path("m1 2q3 6 6 0t6 0z m2 3h2v1")));
  ASSERT_TRUE(icon.ok()) << icon.status();
  const auto& commands = icon->nodes.back().commands;
  ASSERT_EQ(commands.size(), 7U);
  for (size_t index = 1; index <= 2; ++index) {
    EXPECT_EQ(commands[index].op, SvgOp::kCubic);
    const auto start = commands[index - 1].end;
    for (int sample = 0; sample <= 32; ++sample) {
      const double t = static_cast<double>(sample) / 32;
      const auto point = SampleCubic(start, commands[index], t);
      EXPECT_NEAR(point.x, start.x + (6 * t), 0.01);
      EXPECT_NEAR(point.y, 2 + ((index == 1 ? 12 : -12) * t * (1 - t)), 0.01);
    }
  }
  EXPECT_EQ(commands[3].op, SvgOp::kClose);
  EXPECT_EQ(commands[4].op, SvgOp::kMove);
  EXPECT_DOUBLE_EQ(commands[4].end.x, 3);
  EXPECT_DOUBLE_EQ(commands[4].end.y, 5);
  EXPECT_DOUBLE_EQ(commands[6].end.x, 5);
  EXPECT_DOUBLE_EQ(commands[6].end.y, 6);
}

TEST(SvgIconTest, SmoothCubicReflectsOnlyAfterACubic) {
  const auto icon =
      ReadSvgIcon(Icon(Path("M0 0c0 3 2 3 2 0s2 -3 2 0l1 1s1 1 2 0")));
  ASSERT_TRUE(icon.ok()) << icon.status();
  const auto& commands = icon->nodes.back().commands;
  ASSERT_EQ(commands.size(), 5U);
  EXPECT_DOUBLE_EQ(commands[2].control1.x, 2);
  EXPECT_DOUBLE_EQ(commands[2].control1.y, -3);
  EXPECT_DOUBLE_EQ(commands[4].control1.x, 5);
  EXPECT_DOUBLE_EQ(commands[4].control1.y, 1);
}

TEST(SvgIconTest, ArcCubicsFollowTheLargeRadiusSweepWithinAHundredth) {
  const auto icon =
      ReadSvgIcon(Icon(Path("M10000 0 a10000 10000 0 0 1 -10000 10000")));
  ASSERT_TRUE(icon.ok()) << icon.status();
  const auto& commands = icon->nodes.back().commands;
  ASSERT_GE(commands.size(), 2U);
  SvgPoint start = commands.front().end;
  for (size_t index = 1; index < commands.size(); ++index) {
    const auto& command = commands[index];
    ASSERT_EQ(command.op, SvgOp::kCubic);
    for (int sample = 0; sample <= 64; ++sample) {
      const auto point =
          SampleCubic(start, command, static_cast<double>(sample) / 64);
      EXPECT_GE(point.x, -0.01);
      EXPECT_GE(point.y, -0.01);
      EXPECT_NEAR(std::hypot(point.x, point.y), 10000, 0.01);
    }
    start = command.end;
  }
  EXPECT_NEAR(start.x, 0, 0.01);
  EXPECT_NEAR(start.y, 10000, 0.01);
}

TEST(SvgIconTest, RotatedEllipticalArcTakesTheRequestedLongSweep) {
  const auto icon = ReadSvgIcon(Icon(Path("M0 20A20 5 90 11-5 0")));
  ASSERT_TRUE(icon.ok()) << icon.status();
  const auto& commands = icon->nodes.back().commands;
  ASSERT_GE(commands.size(), 2U);
  SvgPoint start = commands.front().end;
  double min_x = start.x;
  double max_y = start.y;
  for (size_t index = 1; index < commands.size(); ++index) {
    const auto& command = commands[index];
    ASSERT_EQ(command.op, SvgOp::kCubic);
    for (int sample = 0; sample <= 32; ++sample) {
      const auto point =
          SampleCubic(start, command, static_cast<double>(sample) / 32);
      const double radius = std::hypot((point.x + 5) / 5, (point.y - 20) / 20);
      EXPECT_NEAR(radius, 1, 0.01 / 5);
      min_x = std::min(min_x, point.x);
      max_y = std::max(max_y, point.y);
    }
    start = command.end;
  }
  EXPECT_LT(min_x, -9.99);
  EXPECT_GT(max_y, 39.99);
  EXPECT_DOUBLE_EQ(start.x, -5);
  EXPECT_DOUBLE_EQ(start.y, 0);
}

TEST(SvgIconTest, CapsExpandedCommandsAcrossAllShapesAt4096) {
  std::string data = "M0 0";
  for (size_t index = 1; index < 4094; ++index) {
    data += "h1";
  }
  const std::string path = Path(data);
  const std::string line = "<line x2='1'/>";
  const auto exactly = ReadSvgIcon(Icon(path + line));
  ASSERT_TRUE(exactly.ok()) << exactly.status();
  EXPECT_EQ(exactly->nodes[1].commands.size(), 4094U);
  EXPECT_FALSE(ReadSvgIcon(Icon(Path(data + "h1") + line)).ok());
  EXPECT_FALSE(ReadSvgIcon(Icon(path + "<circle r='1'/>")).ok());
}

TEST(SvgIconTest, BoundsSourceCommandsEvenWhenArcsHaveCoincidentEnds) {
  std::string data = "M0 0";
  for (size_t index = 1; index < 4096; ++index) {
    data += "a1 1 0 0 0 0 0";
  }
  const auto exactly = ReadSvgIcon(Icon(Path(data)));
  ASSERT_TRUE(exactly.ok()) << exactly.status();
  EXPECT_EQ(exactly->nodes.back().commands.size(), 1U);
  EXPECT_FALSE(ReadSvgIcon(Icon(Path(data) + Path("M1 2"))).ok());
}

TEST(SvgIconTest, RejectsIncompleteAndNonfinitePathGeometry) {
  for (const std::string_view data :
       {"L0 0", "M2", "M0 0Q1 2", "M0 0 L", "M0 0A1 2 0 3 1 3 4", "M1e999 0",
        "M1 2,,3 4", "M0 0Z1 2", "Mnan 0"}) {
    EXPECT_FALSE(ReadSvgIcon(Icon(Path(data))).ok()) << data;
  }
}

}
}
