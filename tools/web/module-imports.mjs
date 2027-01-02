export function importSpecifiers(source, { includeAssets = false } = {}) {
  const specifiers = [];
  for (const match of source.matchAll(/(?:^|[;\n])\s*(?:import|export)\b\s*[^"'`;]*?\bfrom\s*["']([^"']+)["']/g)) {
    specifiers.push(match[1]);
  }
  for (const match of source.matchAll(/(?:^|[;\n])\s*import\s*["']([^"']+)["']/g)) {
    specifiers.push(match[1]);
  }
  for (const match of source.matchAll(/\bimport\s*\(\s*["']([^"']+)["']\s*(?:,|\))/g)) {
    specifiers.push(match[1]);
  }
  if (includeAssets) {
    for (const match of source.matchAll(/\bnew URL\(\s*["'](\.\.?\/[^"']+)["']\s*,\s*import\.meta\.url\s*\)/g)) {
      specifiers.push(match[1]);
    }
  }
  return specifiers;
}
