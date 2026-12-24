#ifndef UMBRA_THEME_OPTIONS_H_
#define UMBRA_THEME_OPTIONS_H_

#include <map>
#include <span>
#include <string>
#include <vector>

#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct DeclaredOption {
  std::vector<std::string> values;
  std::string default_value;

  friend bool operator==(const DeclaredOption&,
                         const DeclaredOption&) = default;
};

using OptionDeclarations = std::map<std::string, DeclaredOption>;

bool ChooseOptions(const OptionDeclarations& declared,
                   std::span<const std::string> entries,
                   std::map<std::string, std::string>& chosen,
                   std::vector<Diagnostic>& diagnostics);

}

#endif
