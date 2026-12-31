#ifndef TEST_ANTUMBRA_DESKTOP_UI_THEME_FIXTURE_H_
#define TEST_ANTUMBRA_DESKTOP_UI_THEME_FIXTURE_H_

#include <gtest/gtest.h>

#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/style.h"
#include "umbra/base/json.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/runtime_loader.h"
#include "umbra/theme/theme_files.h"

namespace lux::desktop_ui::testing {

inline const DesktopTheme& DefaultTheme() {
  static const DesktopTheme* const kTheme =
      new DesktopTheme(OpenDesktopTheme(ThemeRequest{}).value());
  return *kTheme;
}

inline std::string ClassicBundle() {
  const std::ifstream file(std::string(LUX_UI_THEME_DIR) + "/daylight.lux",
                           std::ios::binary);
  std::ostringstream bytes;
  bytes << file.rdbuf();
  return bytes.str();
}

inline std::shared_ptr<umbra::theme::ThemeFeed> LoadedTheme(
    const umbra::theme::Selection& selection) {
  std::vector<umbra::theme::Diagnostic> diagnostics;
  std::shared_ptr<umbra::theme::ThemeFeed> feed = umbra::theme::LoadThemeBundle(
      ClassicBundle(), umbra::theme::EmbeddedContract(), selection,
      diagnostics);
  EXPECT_NE(feed, nullptr);
  return feed;
}

inline const umbra::theme::ThemeResolver& ClassicResolver() {
  static const umbra::theme::ThemeResolver* const kResolver = [] {
    std::vector<umbra::theme::Diagnostic> diagnostics;
    return umbra::theme::ThemeResolver::Create(
               umbra::theme::UnpackBundle(ClassicBundle(), diagnostics).value(),
               umbra::theme::EmbeddedContract(), diagnostics)
        .release();
  }();
  return *kResolver;
}

inline Style ThemeStyle(const umbra::theme::Selection& selection = {}) {
  std::vector<umbra::theme::Diagnostic> diagnostics;
  const std::shared_ptr<const umbra::theme::ResolvedTheme> resolved =
      ClassicResolver().Resolve(selection, diagnostics);
  EXPECT_NE(resolved, nullptr);
  return resolved == nullptr ? Style{}
                             : StyleOf(resolved->tokens, selection.palette);
}

inline std::shared_ptr<const umbra::theme::ThemeLayout> ExampleLayout(
    std::string_view theme, std::string_view name) {
  const std::ifstream file(std::string(LUX_UI_LAYOUT_FIXTURE_DIR) + "/" +
                               std::string(theme) + ".theme.json",
                           std::ios::binary);
  std::ostringstream text;
  text << file.rdbuf();
  const auto manifest = umbra::base::ParseJson(
      text.str(),
      umbra::base::JsonLimits{.max_nesting = 32, .max_entries = 4096});
  EXPECT_TRUE(manifest.ok()) << manifest.status();
  if (!manifest.ok()) {
    return nullptr;
  }
  const auto* object =
      std::get_if<umbra::base::JsonValue::Object>(&manifest->value);
  EXPECT_NE(object, nullptr);
  if (object == nullptr) {
    return nullptr;
  }
  const umbra::theme::LayoutSet set =
      umbra::theme::ReadLayouts(*object, umbra::theme::EmbeddedContract());
  const umbra::theme::ThemeLayout* layout = set.Find(name);
  EXPECT_NE(layout, nullptr) << theme << " has no layout " << name;
  return layout == nullptr
             ? nullptr
             : std::make_shared<const umbra::theme::ThemeLayout>(*layout);
}

}

#endif
