#include "umbra/theme/font_spdx.h"

#include <string>

#include "gtest/gtest.h"

namespace umbra::theme {
namespace {

TEST(FontSpdxTest, AcceptsLicenceExpressions) {
  for (const char* text : {"OFL-1.1", "MIT", "Apache-2.0+", "Apache-2.0 OR MIT",
                           "(MIT AND BSD-3-Clause) OR Apache-2.0",
                           "GPL-2.0-or-later WITH Classpath-exception-2.0",
                           "LicenseRef-Custom", "((MIT))"}) {
    EXPECT_TRUE(IsSpdxExpression(text)) << text;
  }
}

TEST(FontSpdxTest, RejectsMalformedExpressions) {
  for (const char* text :
       {"", " ", "MIT AND", "AND MIT", "(MIT", "MIT)", "MIT MIT", "MIT WITH",
        "MIT WITH AND", "MIT+X", "MIT, Apache-2.0", "()", "MIT OR OR MIT",
        "OFL 1.1", "MIT/Apache-2.0", "LicenseRef-", "LicenseRef-+"}) {
    EXPECT_FALSE(IsSpdxExpression(text)) << text;
  }
}

TEST(FontSpdxTest, LimitsNesting) {
  const std::string shallow = "((((((((MIT))))))))";
  const std::string deep = "(((((((((MIT)))))))))";
  EXPECT_TRUE(IsSpdxExpression(shallow));
  EXPECT_FALSE(IsSpdxExpression(deep));
}

}
}
