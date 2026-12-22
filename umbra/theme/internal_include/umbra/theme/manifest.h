#ifndef UMBRA_THEME_MANIFEST_H_
#define UMBRA_THEME_MANIFEST_H_

#include <vector>

#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct ValidationOptions {
  bool official = false;
};

bool ValidateTheme(const ThemeFiles& files, const Contract& contract,
                   const ValidationOptions& options,
                   std::vector<Diagnostic>& diagnostics);

bool ValidateTheme(const ThemeFiles& files, const Contract& contract,
                   std::vector<Diagnostic>& diagnostics);

bool ValidateTheme(const ThemeFiles& files,
                   std::vector<Diagnostic>& diagnostics);

}

#endif
