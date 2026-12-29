# OpenSSF Scorecard

[OpenSSF Scorecard](https://securityscorecards.dev/) grades a public repository on automated supply-chain checks.
Lux runs it from [`scorecard.yml`](../../.github/workflows/scorecard.yml) on every push to `main`, weekly on
Tuesday at 04:23 UTC, whenever the branch protection rules change and on demand from `main`. The workflow uploads the
SARIF results to code scanning and publishes them to the public viewer at
[scorecard.dev](https://scorecard.dev/viewer/?uri=github.com/LuisAhumadaMartens/Lux), which backs the badge in the
[README](../../README.md). The [public report](https://api.scorecard.dev/projects/github.com/LuisAhumadaMartens/Lux)
and the [workflow results in code scanning](https://github.com/LuisAhumadaMartens/Lux/security/code-scanning)
can differ because they analyse the repository separately.

The workflow follows the shape that the scorecard action requires for publishing results. It has read-only
permissions at the top level, and only the one job adds `security-events: write` for the SARIF upload and
`id-token: write` for the signed publication. It holds no secrets, runs no shell commands and pins both actions to
full commit SHAs, which Dependabot keeps current.

## Checks

| Check | Reachable | State and evidence |
|-------|-----------|--------------------|
| `Binary-Artifacts` | 10 | The repository holds no executables, libraries, archives or Java wrapper JARs. Test media, fuzz corpus files and the generated SPIR-V shader modules are data, not executable formats. |
| `Branch-Protection` | Maintainer | The active [Protect main ruleset](https://github.com/LuisAhumadaMartens/Lux/rules/30064890) requires a pull request. It blocks force pushes and branch deletion, requires zero approvals and has no bypass actors. It has had no required status check since 29 December 2026: under the pre-release merge policy, a promotion can merge without waiting for `ci-ok`, and failures are fixed forward on `staging`. The requirement returns when that policy ends. [Maintainer decision 131](https://github.com/LuisAhumadaMartens/Lux/issues/1499#issuecomment-7902133469) schedules strict status checks, which require pull request branches to be up to date, for the 1.0 release. [Scorecard alert #45](https://github.com/LuisAhumadaMartens/Lux/security/code-scanning/45) remains open. |
| `CI-Tests` | 10 | Every pull request runs [`ci.yml`](../../.github/workflows/ci.yml) and its aggregate `ci-ok` check, but no branch ruleset requires that check before 1.0, so a pull request can merge before it finishes. On 29 December 2026, [alert #50](https://github.com/LuisAhumadaMartens/Lux/security/code-scanning/50) scored 6: it found a CI test for 9 of 14 merged pull requests. |
| `CII-Best-Practices` | Maintainer | The public report recognises [project 18204](https://www.bestpractices.dev/en/projects/18204) at 2 points for a badge in progress. The workflow still reports 0 in [alert #49](https://github.com/LuisAhumadaMartens/Lux/security/code-scanning/49). The badge owner needs to update the registered repository URL to the canonical GitHub casing and verify the lookup on the next workflow run. See [Best Practices answers](best-practices.md) for the remaining criteria. |
| `Code-Review` | Out of reach | Scorecard looks for an approval from someone other than the author on each merged change. Lux has one maintainer, and pull requests are reviewed and merged by integration workers that act through the maintainer's account, so the check scores low. A second human reviewer is the only fix. |
| `Contributors` | 10 | Scorecard detected contributions from three organisations in its public report on 21 December 2026. |
| `Dangerous-Workflow` | 10 | No workflow uses `pull_request_target`, none checks out an untrusted reference with a token, and no script interpolates untrusted event text. CodeQL analyses the workflows for the same patterns on every pull request and every push to `main`. |
| `Dependency-Update-Tool` | 10 | [`dependabot.yml`](../../.github/dependabot.yml) covers vcpkg, GitHub Actions, the npm and pnpm lockfiles and the pip requirements. |
| `Fuzzing` | 10 | Scorecard detects the C++ libFuzzer targets under [`test/fuzz`](../../test/fuzz/README.md). Lux runs these targets in [`fuzz-continuous.yml`](../../.github/workflows/fuzz-continuous.yml). |
| `License` | 10 | [`LICENSE`](../../LICENSE) holds the Apache-2.0 text and GitHub detects it. |
| `Maintained` | Age threshold | Both the public report and [alert #48](https://github.com/LuisAhumadaMartens/Lux/security/code-scanning/48) score 0 because the repository was created on 31 October 2026. It reaches Scorecard's [90-day age threshold](https://github.com/ossf/scorecard/blob/d7552fb3cdc05e9f6426177d3328887304fce554/probes/createdRecently/impl.go) at 07:16:39 UTC on 29 January 2027. Check the first report after the threshold to see the score based on commits and issue activity. |
| `Packaging` | Not yet | No package is published before 1.0.0 ([ADR-0041](../adr/0041-releases-and-package-publication.md)). The score rises when the release pipeline ([#273](https://github.com/LuisAhumadaMartens/Lux/issues/273)) publishes from a workflow. |
| `Pinned-Dependencies` | 10 | Every action reference uses a full commit SHA, which `tools/ci/check_action_pins.py` enforces. Python packages install with `--require-hashes` from [`requirements.txt`](../../tools/ci/requirements.txt), which lists the SHA-256 of every release file. Node packages install with `pnpm install --frozen-lockfile`. Release tools such as emsdk, pnpm and osv-scanner are downloaded at a pinned version and checked against a pinned SHA-256 before use ([process guide](../process.md)). |
| `SAST` | 10 | CodeQL analyses the C++, JavaScript, TypeScript and Python code and the workflows with `security-extended` queries on every pull request and every push to `main`, without cancelling a `main` run for a newer merge, and clang-tidy runs on pull requests that change C++ code. |
| `Security-Policy` | 10 | [`SECURITY.md`](../../SECURITY.md) names the private reporting channel, the scope and the hardening practices. |
| `Signed-Releases` | Not yet | No release exists. [#273](https://github.com/LuisAhumadaMartens/Lux/issues/273) signs each artefact and publishes its provenance. |
| `Token-Permissions` | 10 | Every workflow declares read-only permissions at the top level. Write permissions appear only on the jobs that need them: Pages deployment, the CodeQL upload, the Scorecard upload and the fuzzing issue report. |
| `Vulnerabilities` | Public 10, workflow 9 | On 21 December 2026, the public report found zero known vulnerabilities. The workflow reported [an open parse5 advisory](https://github.com/LuisAhumadaMartens/Lux/security/code-scanning/74) against the documentation site's dependency lockfile. The [dependency security process](../dependency-security.md) tracks remediation. |

"Out of reach" means that the repository cannot raise the score by itself. "Maintainer" means that the change needs
administrator rights. "Not yet" means that the check depends on a 1.0.0 release. "Age threshold" means that Scorecard
holds the score at zero for the initial 90 days.

## Keeping the score honest

The first run of the workflow on `main` sets the baseline. After it, compare the score of each check with the table
above and correct whichever side is wrong; do not change a check's wording to match a score. A check that falls
below its reachable value is a regression, and a pull request that adds a workflow, an unpinned download or a broad
token permission is expected to keep every row at its current state.
