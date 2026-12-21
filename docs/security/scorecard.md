# OpenSSF Scorecard

[OpenSSF Scorecard](https://securityscorecards.dev/) grades a public repository on automated supply-chain checks.
Lux runs it from [`scorecard.yml`](../../.github/workflows/scorecard.yml) on every push to `main`, weekly on
Tuesday at 04:23 UTC, whenever the branch protection rules change and on demand from `main`. The workflow uploads the
SARIF results to code scanning and publishes them to the public viewer at
[scorecard.dev](https://scorecard.dev/viewer/?uri=github.com/LuisAhumadaMartens/lux), which backs the badge in the
[README](../../README.md). Every check below 10 is either fixed or explained on this page.

The workflow follows the shape that the scorecard action requires for publishing results. It has read-only
permissions at the top level, and only the one job adds `security-events: write` for the SARIF upload and
`id-token: write` for the signed publication. It holds no secrets, runs no shell commands and pins both actions to
full commit SHAs, which Dependabot keeps current.

## Checks

| Check | Reachable | State and evidence |
|-------|-----------|--------------------|
| `Binary-Artifacts` | 10 | The repository holds no executables, libraries, archives or Java wrapper JARs. Test media, fuzz corpus files and the generated SPIR-V shader modules are data, not executable formats. |
| `Branch-Protection` | Maintainer | The active [Protect main ruleset](https://github.com/LuisAhumadaMartens/lux/rules/30064890) requires a pull request and a passing GitHub Actions `ci-ok` check. It blocks force pushes and branch deletion, requires zero approvals and has no bypass actors. [Maintainer decision 131](https://github.com/LuisAhumadaMartens/lux/issues/1499#issuecomment-7902133469) schedules strict status checks, which require pull request branches to be up to date, for the 1.0 release. [Scorecard alert #45](https://github.com/LuisAhumadaMartens/lux/security/code-scanning/45) remains open. |
| `CI-Tests` | 10 | Every pull request runs [`ci.yml`](../../.github/workflows/ci.yml) and its aggregate `ci-ok` check before merging. |
| `CII-Best-Practices` | Maintainer | The project is registered as [project 18204](https://www.bestpractices.dev/en/projects/18204). The answers and their evidence are in [Best Practices answers](best-practices.md). The passing badge is earned when all of them are accepted. |
| `Code-Review` | Out of reach | Scorecard looks for an approval from someone other than the author on each merged change. Lux has one maintainer, and pull requests are reviewed and merged by integration workers that act through the maintainer's account, so the check scores low. A second human reviewer is the only fix. |
| `Contributors` | Out of reach | The check needs contributors from several organisations. The project has one maintainer today. |
| `Dangerous-Workflow` | 10 | No workflow uses `pull_request_target`, none checks out an untrusted reference with a token, and no script interpolates untrusted event text. CodeQL analyses the workflows for the same patterns on every pull request and every push to `main`. |
| `Dependency-Update-Tool` | 10 | [`dependabot.yml`](../../.github/dependabot.yml) covers vcpkg, GitHub Actions, the npm and pnpm lockfiles and the pip requirements. |
| `Fuzzing` | Out of reach | Lux fuzzes every parser of untrusted input with libFuzzer in [`fuzz-continuous.yml`](../../.github/workflows/fuzz-continuous.yml). Scorecard recognises only OSS-Fuzz, ClusterFuzzLite and a few language-native frameworks, not a self-hosted libFuzzer job. Adopting ClusterFuzzLite would add a third-party runner image that the dependency policy would need to review, so the check stays low until that is decided. |
| `License` | 10 | [`LICENSE`](../../LICENSE) holds the Apache-2.0 text and GitHub detects it. |
| `Maintained` | 10 | The repository receives commits and issue activity every day. The check scores zero for the first 90 days after creation, which ended on 2027-01-29. |
| `Packaging` | Not yet | No package is published before 1.0.0 ([ADR-0041](../adr/0041-releases-and-package-publication.md)). The score rises when the release pipeline ([#273](https://github.com/LuisAhumadaMartens/lux/issues/273)) publishes from a workflow. |
| `Pinned-Dependencies` | 10 | Every action reference uses a full commit SHA, which `tools/ci/check_action_pins.py` enforces. Python packages install with `--require-hashes` from [`requirements.txt`](../../tools/ci/requirements.txt), which lists the SHA-256 of every release file. Node packages install with `pnpm install --frozen-lockfile`. Release tools such as emsdk, pnpm and osv-scanner are downloaded at a pinned version and checked against a pinned SHA-256 before use ([process guide](../process.md)). |
| `SAST` | 10 | CodeQL analyses the C++, JavaScript, TypeScript and Python code and the workflows with `security-extended` queries on every pull request and every push to `main`, without cancelling a `main` run for a newer merge, and clang-tidy runs on pull requests that change C++ code. |
| `Security-Policy` | 10 | [`SECURITY.md`](../../SECURITY.md) names the private reporting channel, the scope and the hardening practices. |
| `Signed-Releases` | Not yet | No release exists. [#273](https://github.com/LuisAhumadaMartens/lux/issues/273) signs each artefact and publishes its provenance. |
| `Token-Permissions` | 10 | Every workflow declares read-only permissions at the top level. Write permissions appear only on the jobs that need them: Pages deployment, the CodeQL upload, the Scorecard upload and the fuzzing issue report. |
| `Vulnerabilities` | 10 | Dependabot, code scanning and secret scanning alerts are at zero, and the [dependency security process](../dependency-security.md) keeps them there. |

"Out of reach" means that the repository cannot raise the score by itself. "Maintainer" means that the change needs
administrator rights. "Not yet" means that the check depends on a 1.0.0 release.

## Keeping the score honest

The first run of the workflow on `main` sets the baseline. After it, compare the score of each check with the table
above and correct whichever side is wrong; do not change a check's wording to match a score. A check that falls
below its reachable value is a regression, and a pull request that adds a workflow, an unpinned download or a broad
token permission is expected to keep every row at its current state.
