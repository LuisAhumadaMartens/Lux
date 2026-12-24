#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "golden_image.h"
#include "lux/desktop_ui/desktop_ui.h"
#include "offscreen_presenter.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/base/json.h"
#include "umbra/player/text_track.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/library.h"

namespace lux::desktop_ui::testing {
namespace {

using penumbra::desktop::RgbaImage;

struct Rgb {
  double r, g, b;
};

Rgb Hex(int value) {
  return Rgb{((value >> 16) & 255) / 255.0, ((value >> 8) & 255) / 255.0,
             (value & 255) / 255.0};
}

Rgb Mix(const Rgb& a, const Rgb& b, double t) {
  return Rgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
             a.b + (b.b - a.b) * t};
}

double Ridge(double x, double base, double amp, double phase) {
  return base + amp * (0.55 * std::sin(x * 7.3 + phase) +
                       0.30 * std::sin(x * 17.9 + phase * 2.1) +
                       0.15 * std::sin(x * 41.0 + phase * 3.7));
}

Rgb Picture(double u, double v, bool bright) {
  const double horizon = 0.64;
  const bool water = v > horizon;
  const double y = water ? horizon - (v - horizon) * 0.9 : v;
  const double x = water ? u + 0.004 * std::sin(v * 420.0) : u;
  Rgb colour = bright ? Mix(Hex(0x9fc8ff), Hex(0xf6fbff), y / horizon)
                      : Mix(Hex(0x17123f), Hex(0x8f6fd8), y / horizon);
  const double dx = (x - 0.70) * 16.0 / 9.0;
  const double dy = y - (bright ? 0.20 : 0.30);
  if (dx * dx + dy * dy < 0.0049) {
    colour = bright ? Hex(0xfffdf0) : Hex(0xf4d9c4);
  }
  if (y > Ridge(x, 0.40, 0.09, 1.0)) {
    colour = bright ? Hex(0xc5d6ef) : Hex(0x4b3c8c);
  }
  if (y > Ridge(x, 0.50, 0.07, 3.9)) {
    colour = bright ? Hex(0x8ea8d0) : Hex(0x322a6a);
  }
  if (y > Ridge(x, 0.585, 0.035, 5.2)) {
    colour = bright ? Hex(0x54706e) : Hex(0x1a1a44);
  }
  if (water) {
    colour = Mix(colour, bright ? Hex(0x7ba6d8) : Hex(0x0d0c26), 0.35);
    if (std::sin(v * 260.0 + 3.0 * std::sin(u * 9.0)) > 0.96) {
      colour = Mix(colour, Hex(0xffffff), bright ? 0.55 : 0.18);
    }
  }
  if (v > Ridge(u, 0.93, 0.03, 0.4)) {
    colour = bright ? Hex(0xe9eef5) : Hex(0x0a0920);
  }
  return colour;
}

penumbra::desktop::testing::TestFrame Frame(int width, int height,
                                            bool bright) {
  penumbra::ColorSpace color;
  color.matrix = 1;
  penumbra::desktop::testing::TestFrame frame(penumbra::PixelFormat::kI420,
                                              width, height, color);
  const auto code = [](double value) {
    return static_cast<std::uint16_t>(std::lround(value));
  };
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const Rgb c = Picture((x + 0.5) / width, (y + 0.5) / height, bright);
      frame.SetLuma(
          x, y, code(16 + 219 * (0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b)));
    }
  }
  for (int y = 0; y < frame.Layout().chroma_height; ++y) {
    for (int x = 0; x < frame.Layout().chroma_width; ++x) {
      const Rgb c =
          Picture((x * 2 + 1.0) / width, (y * 2 + 1.0) / height, bright);
      frame.SetChroma(
          x, y, code(128 + 224 * (-0.1146 * c.r - 0.3854 * c.g + 0.5 * c.b)),
          code(128 + 224 * (0.5 * c.r - 0.4542 * c.g - 0.0458 * c.b)));
    }
  }
  return frame;
}

std::string Slurp(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  std::ostringstream bytes;
  bytes << file.rdbuf();
  return bytes.str();
}

void ApplyThemeSettings(const std::string& manifest_path,
                        umbra::ui::UiConfig& config) {
  const auto parsed = umbra::base::ParseJson(
      Slurp(manifest_path),
      umbra::base::JsonLimits{.max_nesting = 32, .max_entries = 8192});
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const auto* top = std::get_if<umbra::base::JsonValue::Object>(&parsed->value);
  ASSERT_NE(top, nullptr);
  for (const auto& [name, value] : *top) {
    if (name != "settings") {
      continue;
    }
    for (const auto& [key, setting] :
         std::get<umbra::base::JsonValue::Object>(value.value)) {
      const auto* text = std::get_if<std::string>(&setting.value);
      const std::string s = text == nullptr ? "" : *text;
      using namespace umbra::ui;
      if (key == "ui.progress.rest") {
        config.progress_rest = s == "hidden" ? ProgressRest::kHidden
                               : s == "line" ? ProgressRest::kLine
                                             : ProgressRest::kBuffered;
      } else if (key == "ui.progress.wake") {
        config.progress_wake = s == "hover"       ? ProgressWake::kHover
                               : s == "proximity" ? ProgressWake::kProximity
                                                  : ProgressWake::kAlways;
      } else if (key == "ui.progress.knob") {
        config.progress_knob = s == "never"   ? ProgressKnob::kNever
                               : s == "awake" ? ProgressKnob::kAwake
                                              : ProgressKnob::kAlways;
      } else if (key == "ui.time.mode") {
        config.time_mode = s == "remaining"         ? TimeMode::kRemaining
                           : s == "split_remaining" ? TimeMode::kSplitRemaining
                           : s == "split_total"     ? TimeMode::kSplitTotal
                           : s == "elapsed_remaining"
                               ? TimeMode::kElapsedRemaining
                               : TimeMode::kElapsedTotal;
      } else if (key == "ui.controls.idle") {
        config.controls_idle =
            s == "progress" ? IdleMode::kProgress : IdleMode::kHidden;
      }
    }
  }
}

struct Library {
  std::vector<std::string> ids;
  std::vector<std::string> bytes;
  std::vector<umbra::theme::EmbeddedTheme> extras;
  umbra::theme::ThemeLibrary library;
};

class ThemeRenders : public UiGpuTest {};

TEST_P(ThemeRenders, FromJobs) {
  const char* jobs_path = std::getenv("LUX_RENDER_JOBS");
  const char* out_path = std::getenv("LUX_RENDER_OUT");
  if (jobs_path == nullptr || out_path == nullptr) {
    GTEST_SKIP();
  }
  const std::string out = out_path;
  std::ifstream jobs(jobs_path);
  std::string line;
  auto library = std::make_unique<Library>();
  std::vector<umbra::theme::Diagnostic> diagnostics;
  ASSERT_TRUE(library->library.AddEmbedded(umbra::theme::EmbeddedThemes(),
                                           diagnostics));
  library->ids.reserve(64);
  library->bytes.reserve(64);
  while (std::getline(jobs, line)) {
    std::istringstream words(line);
    std::string kind;
    words >> kind;
    if (kind == "theme") {
      std::string id;
      std::string path;
      words >> id >> path;
      library->ids.push_back(id);
      library->bytes.push_back(Slurp(path));
      const std::string& data = library->bytes.back();
      const umbra::theme::EmbeddedTheme extra[] = {
          {.id = library->ids.back(),
           .compiled = {reinterpret_cast<const std::uint8_t*>(data.data()),
                        data.size()}}};
      ASSERT_TRUE(library->library.AddEmbedded(extra, diagnostics)) << id;
      continue;
    }
    if (kind == "render") {
      std::string name, id, layout_class, scheme, state, picture, settings,
          option;
      int width = 0;
      int height = 0;
      words >> name >> id >> layout_class >> width >> height >> scheme >>
          state >> picture >> settings;
      std::vector<std::string> options;
      std::vector<std::string> hidden;
      while (words >> option) {
        if (option.starts_with("hide=")) {
          std::istringstream names(option.substr(5));
          std::string control;
          while (std::getline(names, control, ',')) {
            hidden.push_back(control);
          }
          continue;
        }
        options.push_back(option);
      }
      std::shared_ptr<umbra::theme::ThemeFeed> feed = library->library.Open(
          id, options, umbra::theme::Palette::kSrgb, diagnostics);
      ASSERT_NE(feed, nullptr) << line;
      umbra::ui::UiConfig config;
      config.layout = layout_class == "tv"       ? umbra::ui::Layout::kTv
                      : layout_class == "mobile" ? umbra::ui::Layout::kMobile
                                                 : umbra::ui::Layout::kDesktop;
      config.theme_layout = feed->SelectLayout(layout_class, "", diagnostics);
      ASSERT_NE(config.theme_layout, nullptr) << line;
      config.hidden_controls = hidden;
      if (settings != "-") {
        ApplyThemeSettings(settings, config);
      }
      penumbra::desktop::testing::OffscreenOptions presenter_options;
      presenter_options.logical_size =
          penumbra::desktop::PixelSize{.width = width, .height = height};
      auto rig =
          std::make_unique<Rig>(Frame(width, height, picture == "day"), config);
      rig->presenter = CreatePresenter(presenter_options);
      ASSERT_NE(rig->presenter, nullptr);
      DesktopUiOptions ui_options;
      ui_options.theme = feed;
      ui_options.contexts.scheme = scheme;
      ui_options.contexts.density = layout_class == "tv"       ? "tv"
                                    : layout_class == "mobile" ? "phone"
                                                               : "desktop";
      auto ui = DesktopUi::Create(rig->presenter->Window(),
                                  rig->harness.Driver(), ui_options);
      ASSERT_TRUE(ui.ok()) << ui.status() << " " << line;
      rig->ui = *std::move(ui);
      auto& harness = rig->harness;
      if (state == "playing") {
        Playing(harness);
      } else if (state == "paused") {
        Paused(harness);
      } else if (state == "focus") {
        Focused(harness);
      } else if (state == "buffering") {
        Buffering(harness);
      } else if (state == "ad") {
        AdLearnMoreFocused(harness);
      } else if (state == "menu") {
        MenuOpened(harness);
      } else if (state == "live") {
        LiveBehind(harness);
      } else if (state == "error") {
        Failed(harness);
      } else if (state == "hidden") {
        ControlsHidden(harness);
      } else if (state == "captions") {
        Playing(harness);
        umbra::player::TextCue cue;
        cue.start_time = 0;
        cue.end_time = 1;
        umbra::player::StyledTextRun run;
        run.text =
            "The lake was quiet before sunrise.\nWe waited for the light.";
        cue.runs.push_back(std::move(run));
        rig->ui->SetCaptionCues({cue}, 500000);
      } else {
        FAIL() << "unknown state " << state;
      }
      static_cast<void>(rig->Render());
      harness.AdvanceMillis(state == "hidden" ? 2000 : 450);
      const RgbaImage image = rig->Render();
      ASSERT_TRUE(WriteFile(out + "/" + name + ".png", ToPng(image)));
      continue;
    }
    if (kind == "sheet") {
      std::string name;
      int columns = 0;
      words >> name >> columns;
      std::vector<RgbaImage> cells;
      std::string cell;
      while (words >> cell) {
        const auto bytes = ReadFile(out + "/" + cell + ".png");
        ASSERT_TRUE(bytes.has_value()) << cell;
        auto image = FromPng(*bytes);
        ASSERT_TRUE(image.has_value()) << cell;
        cells.push_back(*std::move(image));
      }
      constexpr int kGap = 8;
      int cw = 0;
      int ch = 0;
      for (const RgbaImage& each : cells) {
        cw = std::max(cw, each.size.width);
        ch = std::max(ch, each.size.height);
      }
      const int rows = (static_cast<int>(cells.size()) + columns - 1) / columns;
      RgbaImage sheet;
      sheet.size = penumbra::desktop::PixelSize{
          .width = columns * cw + (columns - 1) * kGap,
          .height = rows * ch + (rows - 1) * kGap};
      sheet.pixels.assign(static_cast<std::size_t>(sheet.size.width) *
                              static_cast<std::size_t>(sheet.size.height) * 4,
                          255);
      for (std::size_t i = 0; i < cells.size(); ++i) {
        const int ox = static_cast<int>(i) % columns * (cw + kGap);
        const int oy = static_cast<int>(i) / columns * (ch + kGap);
        const int own_w = cells.at(i).size.width;
        for (int y = 0; y < cells.at(i).size.height; ++y) {
          std::copy_n(
              cells.at(i).pixels.begin() + static_cast<long>(y) * own_w * 4,
              static_cast<long>(own_w) * 4,
              sheet.pixels.begin() +
                  (static_cast<long>(oy + y) * sheet.size.width + ox) * 4);
        }
      }
      ASSERT_TRUE(WriteFile(out + "/" + name + ".png", ToPng(sheet)));
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    Backends, ThemeRenders,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()));

}
}
