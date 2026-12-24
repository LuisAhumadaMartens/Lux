#include "umbra/theme/colour.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/video_filter.h"

namespace umbra::theme {

PortFilterStack ToVideoFilterStack(const ResolvedFilterStack& stack,
                                   Palette palette) {
  ResolvedFilterStack srgb = stack;
  for (ResolvedFilterOperation& operation : srgb.operations) {
    for (auto& [name, colour] : operation.colours) {
      colour = ToExtendedSrgb(colour, palette);
    }
  }
  return ToVideoFilterStack(srgb);
}

}
