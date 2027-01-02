## What and why

<!-- Summary of the change and the motivation. -->

Resolves #

## How it was verified

<!-- Tests added/updated, platforms exercised, streams used. -->

## Checklist

- [ ] Targets `staging`; only the promotion pull request targets `main`
- [ ] Follows the Google C++ Style Guide; clang-format and clang-tidy are clean
- [ ] Respects the layer rule (no platform headers in Umbra; ports independent)
- [ ] Tests added (unit; conformance/golden where relevant; fuzz targets for parsers)
- [ ] New options are in the settings schema, not hard-coded
- [ ] New dependencies are licence-compliant (ADR-0010) and recorded
- [ ] Docs updated (API, settings, compatibility matrix, ADR if a decision changed)
- [ ] No performance-budget regression
