#ifndef LUX_DESKTOP_UI_TEXT_BLOCKS_H_
#define LUX_DESKTOP_UI_TEXT_BLOCKS_H_

#include <string>
#include <utility>
#include <vector>

#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"

namespace lux::desktop_ui {

[[nodiscard]] inline float LineHeight(const FontMetrics& metrics,
                                      float font_size) {
  return (metrics.ascent + metrics.descent) * font_size;
}

[[nodiscard]] inline float BaselineIn(const FontMetrics& metrics,
                                      float font_size, float top,
                                      float height) {
  const float line = LineHeight(metrics, font_size);
  return top + ((height - line) / 2) + (metrics.ascent * font_size);
}

[[nodiscard]] inline TextBlock MakeBlock(const TextShaper& shaper,
                                         const StringCatalogue& catalogue,
                                         std::string text, float font_size) {
  TextBlock block;
  block.shaped = shaper.Shape(text, catalogue.Direction());
  block.text = std::move(text);
  block.font_size = font_size;
  return block;
}

[[nodiscard]] inline std::vector<TextBlock> MakeWrappedBlocks(
    const TextShaper& shaper, const StringCatalogue& catalogue,
    const std::string& text, float font_size, float max_width) {
  std::vector<TextBlock> blocks;
  for (std::string& line :
       WrapText(shaper, catalogue.Direction(), text, font_size, max_width)) {
    blocks.push_back(MakeBlock(shaper, catalogue, std::move(line), font_size));
  }
  return blocks;
}

}

#endif
