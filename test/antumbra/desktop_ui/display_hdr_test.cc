#include "lux/desktop_ui/display_hdr.h"

#include <gtest/gtest.h>

#include "penumbra/desktop/video/presenter.h"

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::PresenterCapabilities;

TEST(DisplayHdrTest, AnSdrWindowKeepsTheMenuOnSdr) {
  EXPECT_FALSE(DisplayShowsHdr(PresenterCapabilities{}));
}

TEST(DisplayHdrTest, AWindowThatCanShowPqOrExtendedLinearIsHdr) {
  PresenterCapabilities pq;
  pq.hdr10_output = true;
  EXPECT_TRUE(DisplayShowsHdr(pq));
  PresenterCapabilities extended;
  extended.extended_linear_output = true;
  EXPECT_TRUE(DisplayShowsHdr(extended));
}

TEST(DisplayHdrTest, AnOffscreenTargetIsNeverHdr) {
  PresenterCapabilities offscreen;
  offscreen.offscreen = true;
  offscreen.hdr10_output = true;
  offscreen.extended_linear_output = true;
  EXPECT_FALSE(DisplayShowsHdr(offscreen));
}

}
}
