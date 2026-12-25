#ifndef LUX_TEST_ANTUMBRA_DESKTOP_UI_THEME_ANIMATION_VECTORS_H_
#define LUX_TEST_ANTUMBRA_DESKTOP_UI_THEME_ANIMATION_VECTORS_H_

#include <fstream>
#include <ios>
#include <iterator>
#include <string>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "umbra/base/json.h"

namespace lux::desktop_ui::testing {

struct AnimationVectors {
  umbra::base::JsonValue document;
  std::string full_section;
  std::string reduced_section;
};

inline absl::StatusOr<AnimationVectors> ReadAnimationVectors() {
  std::ifstream file(LUX_UI_ANIMATION_VECTORS, std::ios::binary);
  if (!file) {
    return absl::NotFoundError("The animation vectors cannot be read");
  }
  AnimationVectors vectors;
  vectors.full_section.assign(std::istreambuf_iterator<char>(file),
                              std::istreambuf_iterator<char>());
  absl::StatusOr<umbra::base::JsonValue> document = umbra::base::ParseJson(
      vectors.full_section,
      umbra::base::JsonLimits{.max_nesting = 32, .max_entries = 1U << 18U});
  if (!document.ok()) {
    return document.status();
  }
  vectors.document = *std::move(document);
  const umbra::base::JsonValue* reduced = vectors.document.Find("reduced");
  if (reduced == nullptr) {
    return absl::InvalidArgumentError("The reduced animations are missing");
  }
  absl::StatusOr<std::string> body =
      umbra::base::SerializeCanonicalJson(*reduced);
  if (!body.ok()) {
    return body.status();
  }
  vectors.reduced_section = *std::move(body);
  return vectors;
}

}

#endif
