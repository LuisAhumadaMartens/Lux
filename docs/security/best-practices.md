# OpenSSF Best Practices answers

Lux is registered with the [OpenSSF Best Practices badge programme](https://www.bestpractices.dev/en/projects/18204)
as project 18204. This page records the answer to every passing-level criterion with its justification and
evidence, so that a maintainer can review the entries on the site against the repository. The site entry is the
record the badge is based on; this page is the evidence behind it. Answers describe the repository as of
2026-12-16. A criterion that Lux does not meet is marked **Unmet**, and each gap has a follow-up issue.

Evidence links use the `main` branch of
[the repository](https://github.com/LuisAhumadaMartens/Lux), shortened to `repo/` in the tables.

## Basics

| Criterion | Answer | Justification and evidence |
|-----------|--------|----------------------------|
| `description_good` | Met | The README opens with what Lux is and the problem it solves: a portable C++ media player engine with an HTMLMediaElement-shaped API for the web, Android, Apple platforms and desktop. https://lux.cat/ and `repo/README.md`. |
| `interact` | Met | The README explains how to obtain the software (build from source; no release exists yet), how to give feedback through the issue tracker and how to contribute. `repo/README.md`, `repo/CONTRIBUTING.md`. |
| `contribution` | Met | CONTRIBUTING.md explains the branch, pull request, review and CI process. `repo/CONTRIBUTING.md`. |
| `contribution_requirements` | Met | CONTRIBUTING.md states the coding standard (Google C++ style, clang-format, clang-tidy), the layering rule, the no-comments rule, the test requirements and the dependency rules. `repo/CONTRIBUTING.md`. |
| `floss_license` | Met | Apache-2.0. `repo/LICENSE`. |
| `floss_license_osi` | Met | Apache-2.0 is OSI-approved. |
| `license_location` | Met | The licence is the top-level LICENSE file. `repo/LICENSE`. |
| `documentation_basics` | Met | The README, the guides and the documentation site cover installation, starting the player, use and security reporting. https://lux.cat/, `repo/README.md`, `repo/docs/guides/`, `repo/SECURITY.md`. |
| `documentation_interface` | Met | Reference documentation exists for the C++ API, the Swift API and the TypeScript API, and the API reference gate fails if an installed public symbol lacks documentation. `repo/docs/api/`, `repo/docs/architecture/`. |
| `sites_https` | Met | The repository, the website and the documentation all use HTTPS. https://github.com/LuisAhumadaMartens/Lux, https://lux.cat/. |
| `discussion` | Met | GitHub issues, pull requests and Discussions are searchable, addressable by URL and open to anyone with a free account. https://github.com/LuisAhumadaMartens/Lux/issues. |
| `english` | Met | All documentation, issues and code are in English. |
| `maintained` | Met | The repository receives commits and issue triage every day, and the roadmap tracks the open milestones. https://github.com/LuisAhumadaMartens/Lux/commits/main, `repo/docs/roadmap.md`. |

## Change control

| Criterion | Answer | Justification and evidence |
|-----------|--------|----------------------------|
| `repo_public` | Met | The repository is public on GitHub. https://github.com/LuisAhumadaMartens/Lux. |
| `repo_track` | Met | Git records each change with its author and date. |
| `repo_interim` | Met | Every pull request and every merge to `main` is public, not only releases. https://github.com/LuisAhumadaMartens/Lux/pulls. |
| `repo_distributed` | Met | Git. |
| `version_unique` | Met | Every commit has a unique identifier, and each integration review records the merge commit. Release version numbers start with 1.0.0 ([ADR-0041](https://github.com/LuisAhumadaMartens/Lux/blob/main/docs/adr/0041-releases-and-package-publication.md)). |
| `version_semver` | Met | Lux uses one SemVer version for every package, as ADR-0012 and ADR-0041 decide. |
| `version_tags` | Unmet | No release exists yet, so nothing is tagged. The release pipeline ([#273](https://github.com/LuisAhumadaMartens/Lux/issues/273)) tags 1.0.0. |
| `release_notes` | Unmet | No release exists yet, so no release carries notes. ADR-0041 plans generated release notes for each release, delivered by [#273](https://github.com/LuisAhumadaMartens/Lux/issues/273). |
| `release_notes_vulns` | N/A | No release exists yet. |

## Reporting

| Criterion | Answer | Justification and evidence |
|-----------|--------|----------------------------|
| `report_process` | Met | Bug reports go through the GitHub issue tracker, which has templates. https://github.com/LuisAhumadaMartens/Lux/issues/new/choose, `repo/.github/ISSUE_TEMPLATE/`. |
| `report_tracker` | Met | GitHub issues. |
| `report_responses` | Met | Every issue in the tracker is labelled, assigned a milestone and answered in its thread. https://github.com/LuisAhumadaMartens/Lux/issues. |
| `enhancement_responses` | Met | Same as `report_responses`. |
| `report_archive` | Met | The issue tracker is public and searchable. https://github.com/LuisAhumadaMartens/Lux/issues?q=is%3Aissue. |
| `vulnerability_report_process` | Met | SECURITY.md publishes the process. `repo/SECURITY.md`. |
| `vulnerability_report_private` | Met | SECURITY.md directs reporters to GitHub private vulnerability reporting, which is enabled. https://github.com/LuisAhumadaMartens/Lux/security/advisories/new. |
| `vulnerability_report_response` | N/A | No vulnerability report has been received. The target is an acknowledgement within 14 days. |

## Quality

| Criterion | Answer | Justification and evidence |
|-----------|--------|----------------------------|
| `build` | Met | CMake presets rebuild the whole project from source with one configure and one build command. `repo/CMakePresets.json`, `repo/CONTRIBUTING.md`. |
| `build_common_tools` | Met | CMake, Ninja and vcpkg. |
| `build_floss_tools` | Met | The Linux desktop and WebAssembly builds need only GCC or Clang, CMake, Ninja and Emscripten, all of which are FLOSS. The Apple slices need Xcode, which the criterion does not require for the other platforms. |
| `test` | Met | GoogleTest suites run through CTest, and [the testing guide](https://github.com/LuisAhumadaMartens/Lux/blob/main/docs/testing.md) documents how to run them. `repo/docs/testing.md`, `repo/CONTRIBUTING.md`. |
| `test_invocation` | Met | `ctest --preset debug`. |
| `test_most` | Met | CI measures C++ coverage on Linux and coverage of the web modules, and publishes both to Codecov. The [run of 22 December 2026](https://github.com/LuisAhumadaMartens/Lux/actions/runs/51088749357) covered 80.4% of C++ branches and 90.7% of C++ lines. The web suites that run on Node alone covered 90.5% of branches and 81.6% of lines. `repo/docs/testing.md`. |
| `test_continuous_integration` | Met | Changes are integrated continuously on `staging`, every pull request runs `ci.yml`, and each promotion to `main` runs the full test matrix. Before 1.0 the branch rulesets allow merges while `ci-ok` is pending, with failures fixed forward. `repo/.github/workflows/ci.yml`, `repo/docs/process.md`. |
| `test_policy` | Met | CONTRIBUTING.md requires unit tests for every change, conformance or golden tests for media behaviour and fuzz targets for parsers. `repo/CONTRIBUTING.md`, `repo/docs/testing.md`. |
| `tests_are_added` | Met | Recent feature pull requests add tests with their code, for example [#1493](https://github.com/LuisAhumadaMartens/Lux/pull/1493) and [#1494](https://github.com/LuisAhumadaMartens/Lux/pull/1494). |
| `tests_documented_added` | Met | The pull request template has a "Tests added" checklist item. `repo/.github/pull_request_template.md`. |
| `warnings` | Met | Every target builds with `-Wall -Wextra -Wpedantic`, and clang-tidy runs with every warning treated as an error. `repo/cmake/LuxTargetOptions.cmake`, `repo/.clang-tidy`. |
| `warnings_fixed` | Met | CI builds with `-Werror` and clang-tidy findings fail the lint job. |
| `warnings_strict` | Met | The set above is strict, and the C++ policy check rejects partial designated initialisers and other patterns that compilers accept. `repo/tools/ci/check_cpp_policy.py`. |

## Security

| Criterion | Answer | Justification and evidence |
|-----------|--------|----------------------------|
| `know_secure_design` | Maintainer | Needs the maintainer's own attestation. The design records show the principles in use: Umbra cannot include platform headers (least privilege and economy of mechanism, enforced by the [layering checks](https://github.com/LuisAhumadaMartens/Lux/blob/main/docs/architecture/layering.md)), the error model fails to a defined state ([ADR-0018](https://github.com/LuisAhumadaMartens/Lux/blob/main/docs/adr/0018-error-model-and-recovery.md)), every network size is bounded by a setting, and parsers reject what they do not understand. |
| `know_common_errors` | Maintainer | Needs the maintainer's own attestation. The hardening practices in SECURITY.md address the errors this software is exposed to: memory corruption and out-of-bounds access (libFuzzer targets for every parser of untrusted input, ASan, UBSan and TSan in CI), unbounded resource use (size limits from settings), XML entity expansion (the MPD and VAST parsers reject DOCTYPE and ENTITY declarations in `umbra/manifest/dash_mpd_parser.cc` and `umbra/ads/vast_parser.cc`), and unexpected URL schemes (the source router accepts only `http`, `https` and `file`). |
| `crypto_published` | Met | Lux uses TLS 1.3 through OpenSSL and the platform stacks, AES-128-CBC for HLS and SHA-256, all published and reviewed. `repo/docs/architecture/cryptography.md`. |
| `crypto_call` | Met | HTTP and TLS use libcurl and OpenSSL, AES uses OpenSSL's `EVP_aes_128_cbc`, and RTSP Digest authentication gets its MD5 and SHA-256 digests from `CryptoProvider::ComputeHash`, which the desktop port serves with OpenSSL's `EVP_Digest`. No hand-written hash remains in Penumbra or Umbra. `repo/docs/architecture/cryptography.md`. |
| `crypto_floss` | Met | Everything that depends on cryptography runs with FLOSS libraries (OpenSSL, libcurl). |
| `crypto_keylength` | Met | AES uses 128-bit keys, TLS uses the OpenSSL defaults and Lux has no setting that enables shorter keys. `repo/docs/architecture/cryptography.md`. |
| `crypto_working` | Met | Default mechanisms use TLS 1.3 and AES. MD5 appears only in RTSP Digest authentication, where the server picks the algorithm and the protocol requires it for interoperability, and AES-CBC only in HLS, where the protocol requires it. |
| `crypto_weaknesses` | Met | Same as `crypto_working`; no default mechanism depends on SHA-1 or on a weak mode outside what an interoperable protocol requires. |
| `crypto_pfs` | Met | TLS 1.3 key exchange is ephemeral, including the hybrid `X25519MLKEM768` group on desktop. `repo/docs/architecture/cryptography.md`. |
| `crypto_password_storage` | N/A | Lux stores no passwords of external users. |
| `crypto_random` | N/A | Lux generates no cryptographic keys or nonces; the TLS and DRM stacks do. |
| `delivery_mitm` | Met | The repository, the website and every CI tool download use HTTPS. No release exists yet. |
| `delivery_unsigned` | Met | No hash is fetched over HTTP. CI tools are downloaded at a pinned version and checked against SHA-256 values committed in the workflows. `repo/docs/process.md`. |
| `vulnerabilities_fixed_60_days` | Met | No known medium or higher vulnerability remains unpatched: Dependabot, CodeQL and secret scanning report no open alert, and the dependency scan runs on a schedule. The open code scanning alerts are OpenSSF Scorecard findings about project practice. `repo/docs/dependency-security.md`. |
| `vulnerabilities_critical_fixed` | Met | Alerts are fixed as soon as they appear, ahead of feature work. `repo/docs/dependency-security.md`. |
| `no_leaked_credentials` | Met | Secret scanning and push protection are enabled and report no alert. https://github.com/LuisAhumadaMartens/Lux/security/secret-scanning. |

## Analysis

| Criterion | Answer | Justification and evidence |
|-----------|--------|----------------------------|
| `static_analysis` | Met | CodeQL analyses the C++, JavaScript, TypeScript and Python code and the workflows, and clang-tidy runs with every warning treated as an error. `repo/.github/workflows/codeql.yml`, `repo/docs/process.md`. |
| `static_analysis_common_vulnerabilities` | Met | CodeQL runs the `security-extended` query suite. |
| `static_analysis_fixed` | Met | No CodeQL alert is open, and a new alert is fixed before feature work. The open code scanning alerts are [OpenSSF Scorecard findings](scorecard.md). https://github.com/LuisAhumadaMartens/Lux/security/code-scanning. |
| `static_analysis_often` | Met | CodeQL runs on every pull request, every push to `main` and weekly, and clang-tidy runs on pull requests that change C++. |
| `dynamic_analysis` | Met | libFuzzer targets for every parser of untrusted input and ASan, UBSan and TSan test runs. `repo/.github/workflows/fuzz-continuous.yml`, `repo/test/fuzz/README.md`. |
| `dynamic_analysis_unsafe` | Met | The C++ code runs under ASan, UBSan, TSan and the libFuzzer targets in CI. `repo/.github/workflows/ci.yml`. |
| `dynamic_analysis_enable_assertions` | Met | The sanitizer and fuzz presets inherit the Debug build type, which leaves `assert` enabled. `repo/CMakePresets.json`. |
| `dynamic_analysis_fixed` | Met | A sanitizer finding fails its nightly or `main` run, which opens or reopens the `ci-health` issue, and continuous fuzzing opens one issue for each finding. Each is fixed forward. `repo/docs/process.md`. |

## Entering the answers

The entries marked **Maintainer** need the maintainer's own statement of knowledge, so they stay "?" on the site
until the maintainer confirms them. The MUST criterion `release_notes` depends on the 1.0.0 release. The SUGGESTED
criterion `version_tags` has an open follow-up.

As of 21 December 2026, the public registration is 96% complete and still lists `crypto_call` as Unmet. The badge
owner can update that answer using the evidence from [#1506](https://github.com/LuisAhumadaMartens/Lux/issues/1506),
and should enter the `test_most` answer from this page, which changed on 25 December 2026. The badge owner also needs
to set the registered repository URL to GitHub's canonical `https://github.com/LuisAhumadaMartens/Lux` and verify that
the next Scorecard workflow run finds the badge.
