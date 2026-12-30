# How we work

Lux is planned and built in the open. This page explains how an idea becomes a decision, and a decision
becomes code.

## The flow

```mermaid
flowchart LR
  Q["Open question"] --> D["Definition issue<br/>type:definition"]
  D -->|debate in comments| R["Recommendation converges"]
  R --> A["ADR pull request<br/>docs/adr/NNNN-*.md"]
  A -->|merged| C["Definition closed<br/>(links ADR)"]
  C -->|unblocks| I["Implementation issues<br/>(sub-issues of an epic)"]
  I --> P["Pull requests"]
```

## Definitions

A **definition** is an open design question that is hard to reverse, crosses layers, or is user-visible. Each
definition issue:

- is titled `[D-NN] Topic` and labelled `type:definition` + `status:needs-discussion`;
- states **context**, **options**, **trade-offs**, a **recommendation**, and the **questions to settle**;
- is debated in comments until a decision is reached;
- closes when its ADR is merged, linking to it.

Implementation issues that depend on a definition are **blocked by** it, so the board shows what can start.

## Architecture Decision Records

ADRs live in [`docs/adr/`](adr/) and follow [`0000-template.md`](adr/0000-template.md). They are numbered,
immutable once accepted, and superseded (never edited) when a decision changes. See
[ADR-0001](adr/0001-record-architecture-decisions.md).

## Milestones, epics and issues

| Level | GitHub object | Example |
|-------|---------------|---------|
| Milestone | Milestone `M1 · First Light` | A demoable increment with exit criteria |
| Epic | Issue `type:epic` | `[M1] Desktop playback pipeline` |
| Work item | Sub-issue `type:feature` / `type:task` | `MP4/fMP4 demuxer` |
| Decision | Issue `type:definition` | `[D-05] Demux strategy` |

Every work item has **scope**, **acceptance criteria**, a **definition of done** and **references**.

### Definition of done (all work items)

- Code follows the Google C++ Style Guide and passes clang-format, clang-tidy and CI on all affected platforms.
- Unit tests (and conformance/golden tests where relevant) cover the change; parsers have fuzz targets.
- Public behaviour is documented; settings are added to the schema, never hard-coded.
- No new dependency without a licence entry (ADR-0010).
- Performance budgets are not regressed.

## Labels

| Prefix | Values | Purpose |
|--------|--------|---------|
| `type:` | `definition`, `epic`, `feature`, `task`, `bug`, `docs`, `research`, `chore` | What kind of issue |
| `layer:` | `umbra`, `penumbra`, `antumbra` | Which architectural layer |
| `area:` | `pipeline`, `network`, `hls`, `dash`, `abr`, `demux`, `decode`, `render`, `audio`, `text`, `ads`, `drm`, `ui`, `design`, `settings`, `api`, `build`, `ci`, `perf`, `testing`, `docs` | Functional area |
| `platform:` | `desktop`, `web`, `android`, `google-tv`, `ios`, `tvos` | Platform-specific work |
| `priority:` | `p0`, `p1`, `p2` | Must / should / could within its milestone |
| `status:` | `needs-discussion`, `blocked` | Workflow state not captured by the board |

GitHub's `good first issue`, `help wanted`, `duplicate` and `wontfix` are kept as well. Labels are declared in
[`.github/labels.yml`](../.github/labels.yml) and milestones are generated from the sections of
[`roadmap.md`](roadmap.md); both are applied with
[`scripts/github/sync_repo_metadata.py`](../scripts/github/sync_repo_metadata.py), so the repository never
drifts from the documents.

## The board

The **Lux Roadmap** GitHub Project tracks every issue with the fields *Status* (Backlog → Defining → Ready →
In progress → In review → Done), *Milestone*, *Layer*, *Platform*, *Priority* and *Size*, and has views for the
board, the roadmap by milestone, the definitions queue, and work by platform.

## Continuous integration

### Branches and tiers

Changes reach `main` through an integration branch, `staging`, and CI runs in three tiers so that each check runs
once at the point where it matters rather than on every pull request.

| Branch | Role | Receives | Required check |
|--------|------|----------|----------------|
| `fix/…`, `feature/…`, `task/…` | One change for one issue | Commits | None |
| `staging` | Integration branch for feature, fix, task and documentation work | Locally verified pull requests | None until 1.0 |
| `promote/…` | Frozen snapshot of `staging` | Created at the commit selected for promotion | None |
| `main` | Release quality and the default branch | Only the promotion pull request from a snapshot | None until 1.0; `ci-ok` reports tier 2 |
| `v*` tags | Releases, cut from `main` | Tags | Tier 3 before tagging |

1. **Tier 1, a pull request into `staging`.** Change classification, workflow lint, the CI helper tests,
   attribution, settings, compatibility and conformance manifest checks always run. The changed paths select the
   rest: C++ formatting, the design token checks, documentation prose and the site build, the shader check, the
   parser instruction budgets, the WebAssembly build and reports, and, for native code, a Linux GCC 15 debug build
   with the unit tests and a macOS debug build. Android packaging runs for changes to its own paths, without
   the emulator suites. Apple packaging and simulator jobs run in tier 2. A web-only change does not build native
   code, and a documentation-only change runs only the classification, lint and documentation checks. CodeQL
   analyses every pull request.
2. **Tier 2, the promotion pull request from a frozen snapshot into `main`.** Every check that the `full-ci` label selects
   runs here, over the combined changes: clang-tidy and the feature policy, the Linux and macOS build matrix,
   libFuzzer smoke, the C++ API reference, the licence inventories, the remote conformance probe,
   the WebAssembly test suites and size comparison, the Apple simulators, the Android packages, the browser and Web
   MSE conformance, the ad matrix and the live origins. Fix a failure on `staging` with an ordinary pull
   request. The orchestrator cuts a fresh snapshot containing that fix. The `full-ci` label runs tier 2 early
   on a pull request into `staging`.
3. **Tier 3, nightly on `main` and before every release tag.** The Windows engine build (nightly and manual runs
   only until the Windows work in M11; it still runs on any pull request that touches the Windows pressure or display gamut readers), the sanitizer suites (ASan with UBSan on Linux and
   macOS, TSan on Linux), continuous fuzzing, the long timing checks (the
   ambient-fill and theme animation cadence checks, the A/V capture smoke check and the CTest tests labelled
   `realtime`, which the build matrix leaves out on pull requests), the A/V full matrix, the
   dependency scans and the Android emulator suites. These also run on each push to `main`, when a workflow
   triggers on pushes. A failure here does not block a merge: the [main health workflow](../.github/workflows/main-health.yml) opens or
   reopens the `ci-health` issue, and continuous fuzzing opens one issue for each finding.

No check runs less than before a change reaches `main` or a release; checks run less often and at the tier where
they catch problems most cheaply.

A pull request into `main` sets the classifier's
`full_ci` output, so `ci-ok` requires the tier 2 job set; any other pull request without `full-ci` requires the tier
1 set. A job that the changed paths do not select must report a skip, which `ci-ok` counts as a pass.

Adding `full-ci` starts a new CI run for the pull request with tier 2 selected. Adding any other label starts no CI
jobs. GitHub records skips under names beginning with `Ignored label /`, so those skips cannot replace `ci-ok` or
the individual CI results already on the commit. Removing a label starts no CI run.

**Promotion.** The orchestrator cuts a `promote/<name>` branch at the `staging` commit selected for promotion.
Keep that branch frozen while the full matrix runs. To open the promotion pull request or update its description,
the orchestrator runs the helper with a `gh` login that starts CI.

```sh
python3 tools/ci/promotion_pr.py --repo LuisAhumadaMartens/Lux --head promote/release-name --publish
```

The helper includes only pull requests from `staging` whose merge commits are in the snapshot and are still
pending on `main`. It repeats their closing references so that issues close when the changes reach the default
branch. Omitting `--publish` prints the description. For a preview of current `staging`, omit `--head` as well.
The orchestrator uses a merge commit to keep the verified snapshot in `main`'s ancestry.

Until 1.0, the pre-release merge policy lets the orchestrator merge a promotion pull request without waiting for
`ci-ok`. Tier 2 still runs; fix its failures forward on `staging`.

**Releases.** Before tagging, run the release checks on `main`:

```sh
gh workflow run release-checks.yml --ref main
```

[`release-checks.yml`](../.github/workflows/release-checks.yml) starts every tier 3 workflow on the branch named by
its `ref` input and links them in its summary. Tag the release only when they all pass.

### Pull request checks

Change classification, workflow lint, settings, compatibility and conformance manifest checks and `ci-ok` run on
every pull request. The changed paths select C++ formatting, the three design token checks, documentation prose
and the site build.

While Lux is in early development, `ci-ok` can pass when a required pull request job fails at the same
named steps as its counterpart in the most recent push run of CI on `main` that concluded with success or failure.
Scheduled and manually dispatched runs on `main` do not count as that run.
The check logs which jobs share a failure. A new failed step, matrix job or reusable workflow job still fails `ci-ok`.
Cancelled jobs and pushes to `main` stay strict. [#2336](https://github.com/LuisAhumadaMartens/Lux/issues/2336)
tracks removal of this policy before 1.0.

[`main_failures.py`](../tools/ci/main_failures.py) makes the comparison and waives nothing unless its evidence
is complete:

- It reads the jobs of the selected attempt of the run on `main` and of the pull request's own attempt.
  A re-run that starts on `main` during the check cannot change the answer. A listed job from another
  attempt, or an unfinished job in the attempt on `main`, waives nothing. A pull request re-run must list
  the same jobs as its first attempt so a failed matrix job left over from an earlier attempt still blocks.
- It reads every page of both job lists and waives nothing when a list is short or changes while it is read.
- It assigns every job of the pull request run to exactly one job of the workflow file. A job skipped before
  its matrix expanded keeps its unexpanded name and counts as accounted for. Any other job that no workflow
  job claims, or that two could claim, waives nothing for the whole run, so a new or renamed matrix job
  cannot hide behind a shared failure.
- A failed request to GitHub, a truncated response or a response of an unexpected shape waives nothing.

In each of these cases the step logs the reason and `ci-ok` then judges the run without a waiver.

A pull request that changes a `.cc`, `.h`, `.inc`, `.mm` or `.m` file (tests and `.in` templates included), a
`CMakeLists.txt`, `CMakePresets.json`, `vcpkg.json`, a file under `cmake/` or `penumbra/desktop/video/shaders/`, or
the CI workflow also runs **Linux x64 GCC 15 (pull request)** and **macOS arm64 Xcode 26.6 (pull request)** unless
the full suite already builds those legs. The Linux job builds the `debug` preset, checks that the generated
shaders match their sources and runs the tests labelled `unit`, except `realtime` ones. The macOS job builds the `debug` preset. GCC rejects some code that Clang accepts, for example a
range-based `for` loop that binds `const std::string&` to string literals: Clang does not report that loop when
the temporary has a destructor, so local builds also run `tools/ci/check_range_loops.py` (see
[Contributing](../CONTRIBUTING.md)). When the shader check fails, the `shaders-regenerated` artefact holds the files
to commit.

Apply `full-ci` to run both native licence
inventories and the remote conformance probe, and to enable the builds, clang-tidy, libFuzzer,
A/V smoke and the C++ API reference for the affected paths.

Changes to the engine or its parser benchmarks also run the [parser instruction budgets](architecture/performance-budgets.md#parser-instruction-counts)
without `full-ci`.

Opening, reopening, labelling or pushing commits to a pull request starts CI and change classification.
Opening, reopening or pushing commits to a pull request starts CodeQL, which analyses every language on every
pull request and ignores labels. Editing a pull request description does not restart either workflow. Each workflow cancels superseded runs for the same pull request. Pushes to `main` always
select the full suite. Each workflow except CodeQL lets its active `main` run finish and keeps only the newest push pending. CodeQL
gives every push to `main` its own group and never cancels it, so every merge commit receives a completed analysis.
Scheduled and manual runs select the full suite and have separate groups for each run. The CI schedule runs
nightly at 02:13 UTC. A scheduled CodeQL, Apple packages or Android run cancels itself when a push run for the
same commit is queued or running. A scheduled CI run stays queued or running when a push covers the same commit.
The scheduled playback job checks playback evidence, plays FFmpeg multicast MPEG-TS and, on Linux, plays the DASH
VOD and live period vectors. It builds the playback tools on Linux and macOS in parallel with the full desktop
build and test jobs, and publishes JUnit and playback evidence in the `playback-reports-*` artefacts.
Each applicable check runs after the playback tools build, even if another playback check fails.
A CI workflow test rejects a duplicate check in any workflow that has work only a
scheduled run performs. CodeQL is the exception to the newest-only queue on `main`: each merge commit has its
own group, so every merge gets a completed analysis. See the [CI workflow](../.github/workflows/ci.yml).

The Apple packages workflow ([`apple.yml`](../.github/workflows/apple.yml)) and the dependency security scan
([`dependency-scan.yml`](../.github/workflows/dependency-scan.yml)) follow the same queue policy as CI and CodeQL:
one group for each pull request that cancels superseded runs, one group for `main` that finishes the active run and
keeps only the newest push pending, and a separate group for every scheduled or manual run.
Pull requests into `main` and pull requests labelled `full-ci` select Apple packaging, the simulator matrix and
the C++ probes regardless of changed paths. Ordinary pull requests into `staging` select only the Linux
packaging gate and result check. Restore Apple simulator coverage on staging pull requests before 1.0.
Apple packages reports `apple-ok` on each pull request head, including documentation-only changes.
The check requires success for every selected job and a skipped result for every unselected job.
Adding `full-ci` reruns the check with the simulator matrix. Other labels leave the existing `apple-ok` check
in place. The scheduled and manual runs and qualifying pushes to `main` select the macOS jobs.
The dependency scan is a tier 3 workflow: it runs on its daily and weekly schedules, on manual dispatch and from the
release checks, never on a pull request.

The main health workflow ([`main-health.yml`](../.github/workflows/main-health.yml)) keeps one issue labelled
`ci-health` in step with `main`. It runs when a main workflow finishes, daily at 05:41 UTC and on manual
dispatch, and waits two minutes first so that a burst of merges updates the issue once. Its script,
[`main_health.py`](../tools/ci/main_health.py), takes the latest completed success or failure of every active workflow
on `main`, ignoring cancelled and superseded runs. For each failure it lists the failing jobs and, from the job logs,
the failing CTest and GoogleTest names. It also counts open code-scanning and Dependabot alerts. The script rewrites
only the section between `<!-- health:start -->` and `<!-- health:end -->` in the issue body, creates the issue
when `main` fails and none exists, reopens a closed one, and closes it with a comment once every workflow passes and no
alert is open. The workflow uses GitHub's own API and no AI. The default workflow token cannot read Dependabot
alerts, so the report says they could not be read until the repository secret `MAIN_HEALTH_TOKEN` holds a token with
read access to Dependabot alerts. Run `python3 tools/ci/main_health.py --repository <owner>/<name> --dry-run` to print
the report without touching the issue.

The daily report workflow ([`daily-report.yml`](../.github/workflows/daily-report.yml)) emails the maintainer a digest
of the previous 24 hours at 14:17 UTC, which is early morning in Pacific time, and on manual dispatch. Its script,
[`daily_report.py`](../tools/ci/daily_report.py), uses only the Python standard library and the `gh` command. It
puts anything needing attention first (a failing `main`, new security alerts, issues opened by automation or agents,
such as bug, security, `ci-health` and follow-up issues) and then totals, the health of `main`, open alert counts,
pull requests grouped by milestone, issues, milestone progress with the change over the window, and the open pull
request queue with anything waiting more than 48 hours. The message has plain-text and HTML parts and is sent
through the Resend HTTP API from `dev@mail.lux.cat` with the recipients as the reply-to address, because
`mail.lux.cat` has no inbox. The workflow reads the repository token and, optionally, `MAIN_HEALTH_TOKEN` for alerts
the default token cannot read. The job runs in the `report` environment, which only `main` can use. The maintainer
sets two secrets in that environment: `REPORT_API_KEY`, a send-only Resend key scoped to `mail.lux.cat`, and
`REPORT_TO`, one or more recipients separated by commas. The recipient and the key never appear in the repository, the
logs or the job summary. When either secret is missing, the job writes the report to the job summary and succeeds.
Run
`python3 tools/ci/daily_report.py --repository <owner>/<name> --dry-run` to print the report without sending it.

The Web MSE conformance workflow ([`web-conformance.yml`](../.github/workflows/web-conformance.yml)) builds the
WebAssembly engine on macOS and plays the [MSE conformance streams](architecture/web-port.md#tests) in Chromium,
Google Chrome, Microsoft Edge, Firefox, WebKit, and Safari. The macOS job also runs Safari on iPhone and iPad
simulators, except when only the threaded parity failure drill is selected. The job logs browser versions and uploads
Playwright traces or Safari WebDriver screenshots and player state when a stream fails. The pre-click MSE readiness
check waits for the media element's `canplay` event in the page, with a 15 s deadline measured there. Safari simulator
command latency therefore does not consume the readiness budget. When a Safari WebDriver session
stops answering during a stream, the suite starts a new driver and session, logs a warning and plays that stream once
more. A stream that fails while its session still answers is never repeated. It runs on
promotion pull requests, pull requests labelled `full-ci` and pushes to `main` that match the workflow's path
filters, nightly at 03:41 UTC, and on manual dispatch. A Linux job downloads the engine and plays the same streams
in Chrome on an Android emulator whenever the desktop job runs.

The Web ad matrix workflow ([`ad-matrix.yml`](../.github/workflows/ad-matrix.yml)) builds the WebAssembly engine on
Linux and runs the [ad scenarios](guides/ima-ads-web.md#regression-matrix) in Chromium, Google Chrome, Microsoft Edge,
Firefox and WebKit with the real IMA SDK. It runs on promotion pull requests, pull requests labelled `full-ci` and
pushes to `main` that touch ad or UI code, nightly at 04:23 UTC, and on manual dispatch. The nightly run also plays Google's sample ad tag. A manual run can mask
the ad in every scenario to prove that the matrix fails. It uploads the result reports, the compatibility page
regenerated from them, and traces of failed scenarios. It is not part of `ci-ok`.

[ADR-0021](adr/0021-testing-strategy.md) defines the testing strategy and the merge/release evidence
boundary. The table below describes implemented jobs, not its staged future gates. Missing assets,
calibrated thresholds or real-device/output results remain explicit evidence gaps, not passing checks.

| Job | What it does |
|-----|--------------|
| **Classify changes** | Lists the changed paths and decides whether the C++ matrix and the documentation site checks are needed ([`tools/ci/classify_changes.py`](../tools/ci/classify_changes.py)). |
| **Lint workflows** | Runs actionlint 1.7.12 (checksum-verified download), CI helper regression tests and YAML-based action pin checks ([`tools/ci/check_action_pins.py`](../tools/ci/check_action_pins.py)). |
| **Check C++ formatting** | Runs the pinned `scripts/format --check` over owned sources and prints diffs on failure. |
| **Check C++ lint and feature policy** | Builds `debug` with pinned Linux Clang, runs clang-tidy over every owned translation unit with `WarningsAsErrors: '*'`, and enforces the ADR-0013 feature policy. |
| **Build the C++ API reference** | Installs the pinned Doxygen 1.18.0 (checksum-verified download), proves with fixtures that undocumented and stale symbols fail, builds the reference from the installed headers and the `docs/api/cpp/` sidecars with every warning fatal, and uploads the HTML as the `cpp-api-reference` artefact. See [C++ API reference](../CONTRIBUTING.md#c-api-reference). |
| **Check compiled shaders** | When a change touches the desktop HLSL sources or their generated outputs, `tools/shaders/` or the `sdl3-shadercross` port, configures `debug` on Linux, compares the generated shaders with their sources and uploads the `shaders-regenerated` artefact. It also checks the vertical effect coordinates on SDL GPU with lavapipe. It runs with or without `full-ci`. |
| **Check AI attribution** | On pull requests, fails when a commit has an assistant author or committer identity, a `Co-Authored-By` trailer naming one, or an attribution footer, or when the pull request title or description carries a footer such as "Generated with Claude Code" or a robot emoji ([`tools/ci/check_ai_attribution.py`](../tools/ci/check_ai_attribution.py)). It reads the pull request text from the event, so after editing a description push a commit to run it again. The same job rejects an added line that spells the repository `LuisAhumadaMartens/Lux` with a lower-case `l` ([`tools/ci/check_repository_casing.py`](../tools/ci/check_repository_casing.py)); lines already on the base branch are not read. Always contributes to `ci-ok`. |
| **Validate settings** | Runs the stdlib-only TOML validator, base-revision compatibility checks, validator unit tests and deterministic parser fuzz smoke; always contributes to `ci-ok`. See [`settings/README.md`](../settings/README.md#validation). |
| **Validate compatibility matrix** | Validates the matrix data, tier rules and evidence for supported cells, runs generator regression tests and checks the generated documentation and release-testing input for drift. See [`tools/compatibility/`](../tools/compatibility/). |
| **Validate conformance manifest** | Validates the conformance manifest with the stdlib-only checker, rejects a stale attribution page, runs the parser and fetcher unit tests (local HTTP fixture, PyYAML parity required) and generates and verifies the synthetic clips offline; always contributes to `ci-ok`. See [`test/conformance/README.md`](../test/conformance/README.md#continuous-integration). |
| **A/V synchronisation smoke check** | A tier 3 check: runs on pushes to `main`, nightly and on manual dispatch, never on a pull request. One Linux job tests the analyser, generates and probes one short clip per container, captures a short MP4 through the headless desktop player, enforces the measured tolerance and uploads its JSON/SVG report. The change classifier and `ci-ok` require success for relevant changes and accept a skip otherwise. |
| **A/V synchronisation full matrix** | In `av-sync-full.yml`, runs weekly with manual dispatch available. Linux and macOS generate and probe ten-minute MP4, MPEG-TS and WebM variants at all required frame and audio rates. Each job enforces the timing tolerance on an eight-second clip and the ten-minute, 25 fps, 48 kHz variant played through the desktop capture sinks. The Linux jobs gate the workflow. The macOS jobs report only (`continue-on-error`), because the hosted virtual machine freezes the presenter for 100 to 650 ms several times in ten minutes, which the harness cannot compensate for. A physical Mac runner would restore the gate. The workflow uploads the JSON and SVG reports each cell produces. See [`test/av_sync/README.md`](../test/av_sync/README.md). |
| **Playback evidence tests** | On scheduled and manually dispatched runs, the Linux GCC and macOS build jobs play stamped clips headlessly and check each evidence log. The jobs upload the logs and reports. See the [conformance README](../test/conformance/README.md#evidence-tests). |
| **Apple HLS playback** | In `apple-hls.yml`, runs on Linux weekly and on manual dispatch outside `ci-ok`. One job reports availability for published HLS vectors. An independent job builds the headless player, checks 7 s of playback for every variant of the advanced MPEG-TS and fragmented MP4 examples, and retains playback and rendition evidence through the end of four original masters. See [`test/conformance/README.md`](../test/conformance/README.md#apple-hls-examples). |
| **DASH-IF validation** | In `dash-validator.yml`, runs when the DASH fixture generator or the validator image or script changes, and on manual dispatch, outside `ci-ok`. One Linux job checks the four generated DASH presentations with the pinned DASH-IF conformance software. See [`test/conformance/README.md`](../test/conformance/README.md#dash-if-validation). |
| **Apple C++ probes** | In `apple-cxx-probe.yml`, runs on tier 2 pull requests, weekly, on manual dispatch and on pushes to `main` that change the probe inputs. A macOS job runs `tools/cxx-probe` at the Apple deployment floors (iOS 17.0 and tvOS 17.0 compile-link, macOS 14.0 run) and fails if `std::print` or floating-point `std::format` stops passing there. It is not part of `ci-ok`. |
| **Probe remote conformance vectors** | Probes remote DASH vectors and every download source, then fetches and verifies the small downloads. A failed or cancelled probe fails `ci-ok` on a full run. |
| **Linux x64 GCC 15**, **Linux x64 Clang 21**, **macOS arm64 Xcode 26.6** | Configure, build and test the `debug` and `release` presets, including the layering, C++ feature probe, installed-consumer, vcpkg manifest and fuzz corpus replay tests. The Clang job is instrumented for coverage and the `Publish coverage` job uploads its C++ and web lcov to Codecov (informational; see the [testing guide](testing.md#code-coverage)). |
| **Linux x64 Clang 21 ASan/UBSan**, **Linux x64 Clang 21 TSan**, **macOS arm64 Xcode 26.6 ASan/UBSan** | Run the complete CTest suite under each applicable sanitizer, verify instrumentation in Lux compile commands and dependency archives, and preserve the output of deliberately failing opt-in canaries. |
| **Linux x64 Clang 21 libFuzzer smoke** | Builds the `fuzz` preset with the pinned Clang, libFuzzer and ASan/UBSan-instrumented dependencies, replays every corpus and runs every registered fuzz target with the fixed `-runs`, `-seed`, `-rss_limit_mb` and `-timeout` budget. It publishes per-target text-parser coverage reports and container-parser coverage, then proves with opt-in canaries that a crash, a leak, running out of memory and a timeout each fail the run and keep a reproducer. The `fuzz-reports` artefact contains logs, statistics, reproducers and coverage reports. See [fuzz targets](../test/fuzz/README.md). |
| **Windows x64 clang-cl 22 MSVC STL** | Installs the manifest's desktop and test dependencies for the `x64-windows-clang` overlay triplet, then configures, builds and tests the engine (Umbra and the Penumbra interface, no port) with the `windows-debug` and `windows-release` presets, including the layering, C++ feature probe, installed-consumer and vcpkg manifest tests. Target dependencies and `tools/cxx-probe` use clang-cl with the MSVC STL. The job publishes the probe matrix and JUnit reports as `reports-windows-clang-cl`. Sanitizers are not run on Windows yet. |

| **Check documentation prose** | Runs `typos` (`en-gb`) over every Markdown file and Vale with the Google style over changed Markdown; Vale's error-level rules block. See [CONTRIBUTING.md](../CONTRIBUTING.md#documentation-site). |
| **Documentation site** | Calls [`.github/workflows/pages.yml`](../.github/workflows/pages.yml): builds the Starlight site with warnings as errors, assembles the Pages artefact and checks internal links and anchors with lychee. A separate job deploys on `main`. |
| **Release themes** | In `release-themes.yml`, attaches the official theme bundles, the `lux-theme` host tools and their SHA-256 list to a published release. It does a dry run for changes to the workflow or `tools/design/theme_release.py`, with the macOS tool only under `full-ci`, and on manual dispatch. See [release assets](architecture/theme-bundle.md#release-assets). |
| **WebAssembly** | On Linux only, changes to CMake, presets, settings schemas or web loader inputs configure, build and run the `wasm-debug`, `wasm-release` and `wasm-threaded` presets with pinned Emscripten and Node.js, then run the Chromium isolation-aware loader smoke test. |
| **ci-ok** | Checks the result of every job in `ci.yml` against the event, label and changed paths. |

The A/V smoke check runs on every push to `main`, nightly and on manual dispatch.
The scheduled/manual full matrix is a separate workflow, so it does not start
with every pull request or push.

The classify job also checks the committed error catalogue and its generator
tests with Python 3.11+, including documentation-only changes. This prevents
catalogue/SDK/reference drift from escaping the C++ path filter.

**Aggregate check.** `ci-ok` runs even when a dependency fails or is skipped. It requires each selected
job to succeed and each unselected job to report a skip. A failure, cancellation or missing classifier
decision fails the check.

Linux ASan enables leak detection. Apple's ASan runtime reports that
`detect_leaks` is unsupported, so that option is omitted on macOS.

**Pull request path filters (ADR-0012).** A labelled pull request skips the C++ matrix when every changed path is documentation, including `docs/**`
except `docs/cpp-features.md` (the C++ probes read it), top-level `*.md`, any `README.md`, `.github/ISSUE_TEMPLATE/**`,
`.github/pull_request_template.md`, `.github/labels.yml`, `.github/CODEOWNERS`, `LICENSE`, `NOTICE`, the site
project `tools/site/**` and the prose-check configuration (`.typos.toml`, `.typos-adr.toml`, `.vale.ini`,
`tools/vale/**`). The
documentation site and prose jobs run when any changed path is Markdown, `docs/**`, `tools/site/**`, prose-check
configuration, a public header under a layer's `include/` directory, a TypeScript declaration under `web/`,
`settings/**`, `.github/workflows/**` or
`tools/ci/**` ([ADR-0022](adr/0022-documentation-site-and-api-reference.md)). An empty or unavailable diff selects every path category. Pull requests compare against their
base branch. Renames classify both the deleted and added paths;
NUL-delimited Git output preserves literal Unicode, tab and newline filenames.

The classifier separately decides whether the **C++ API reference** job runs: for changes to `docs/api/**`, an `include/` directory under `umbra/` or `penumbra/`, `test/consumer/examples/**`, `tools/cpp-reference/**`, `errors/**`, `tools/errors/**` or the CI workflow, and, failing closed, for an empty diff or an event without a comparable base. On a labelled pull request, a change to the sidecars alone skips the C++ matrix but still builds the reference. `ci-ok` requires the job to succeed when it is needed and to be skipped otherwise.

Every pull request publishes WebAssembly size and startup reports for both release bundles against its base.
An ordinary documentation pull request can share one build when the two trees have the same build inputs.
The `wasm` classifier selects the changes that need the engine checks, and the full tier runs Wasm conformance
when the classifier selects it. `ci-ok` requires the report job to succeed on each pull request, including its
size and heap gates. The ambient-fill
and theme animation browser tests time playback cadence only outside pull requests. Its inputs include
CMake files and presets, the vcpkg manifest, Umbra code, the Penumbra interface and web port code, error
catalogues, settings schemas, Wasm tools, the web loader and its smoke tests, and CI workflow changes. The
[web build guide](architecture/web-build.md) describes the reports.

**Toolchains.** Runners are named explicitly, never `*-latest`. Linux uses `ubuntu-26.04` with `g++-15` and
`clang++-21` (libstdc++ 15) plus `nasm` for the x64 FFmpeg and dav1d builds. macOS uses `macos-26` (arm64) with
`DEVELOPER_DIR=/Applications/Xcode_26.6.app/Contents/Developer`, the ADR-0013 Xcode floor. Each job prints its
compiler, CMake, Ninja and runner image versions and publishes its C++ feature probe matrix in the job summary and
in the `reports-<leg>` artefact, together with the JUnit reports. The matrix describes that runner's toolchain only;
[`docs/cpp-features.md`](cpp-features.md) decides what is allowed.

**vcpkg.** Each job checks out `microsoft/vcpkg` at a fixed commit verified against the manifest's
`builtin-baseline`, bootstraps it, and uses the `files` binary cache stored with `actions/cache`. The cache
key combines the leg, triplet, the fixed baseline and a hash of
`vcpkg.json` and the overlay triplets. Sanitizer triplets are distinct from the ordinary build triplets and from
each other; their cache keys cannot reuse unsanitized or differently instrumented binaries. Partial matches
remain scoped to the same sanitizer leg, and vcpkg reuses or rebuilds packages by ABI hash. The fuzz smoke
uses the `x64-linux-asan` triplet without the desktop port, under its own `vcpkg-v2-fuzz-` cache key. The cache is saved
right after the first configure, so a later test failure does not discard a cold build.

**Closed pull requests.** The [cancel workflow](../.github/workflows/cancel-closed-pr.yml) runs when a pull request
is merged or closed. It checks out `tools/ci/cancel_runs.py` from the base commit and cancels every queued or running
`pull_request` run for the head commit that was created no later than the close, so merged branches stop competing
with `main` for runners, while a late job leaves the runs of a reopened pull request alone. Its job never runs code from
the pull request. The same script backs the scheduled duplicate check, which runs only on the
schedule. These jobs are the only ones with `actions: write`, and `test_security_automation.py` lists them as trusted.

**Other rules.** Default token permissions are `contents: read`, checkouts do not persist credentials, superseded
pull request runs are cancelled, and every job has a timeout. Only the main-only deploy jobs in CI and the
manual Pages deployment workflow request `pages: write` and `id-token: write`; the reusable site build has
only read permissions.

**Pinned actions.** Every action is pinned to a full commit SHA. Workflow files carry no comments and this page
does not repeat the pins, so neither can go stale: the release behind a pin is recorded in the pull request that
set it, in Dependabot's title and description or in the author's description for a manual change. To resolve a
pin, `git log -S <sha> -- .github/workflows` finds the commit, and so the pull request, that introduced it, and
`gh api repos/<owner>/<repo>/tags --paginate --jq '.[] | select(.commit.sha == "<sha>") | .name'` lists the
upstream tags that point at it.

| Action | Used for |
|--------|----------|
| `actions/checkout` | Checking out Lux, and vcpkg at the manifest baseline, in CI and CodeQL. |
| `actions/cache/restore`, `actions/cache/save` | The vcpkg binary cache: CI restores and saves it; CodeQL only restores it. |
| `actions/upload-artifact` | Build, probe and sanitizer reports from the CI matrix. |
| `github/codeql-action/init`, `github/codeql-action/analyze` | CodeQL code scanning. |

actionlint is a release binary rather than an action. Its version and SHA-256 are set in the **Lint workflows**
job's environment (`ACTIONLINT_VERSION`, `ACTIONLINT_SHA256`), and Dependabot does not update it.

Doxygen is likewise a release binary: its version and SHA-256 are set in
[`tools/cpp-reference/doxygen.py`](../tools/cpp-reference/doxygen.py), and Dependabot does not update it.

The pin checker parses YAML mapping keys with PyYAML 6.0.3 (MIT, CI-only), pinned in
[`tools/ci/requirements.txt`](../tools/ci/requirements.txt), which lists the SHA-256 hash of every release file and is
installed with `--require-hashes`. It ignores names, comments and script scalar
text and unrelated `env`/`with` keys. It checks job and step action references (including composite action
steps), quoted/flow mappings, multiline values, anchors and merge keys, and fails on invalid YAML or
non-string action references. Remote actions and reusable workflows require a full commit SHA; Docker
actions require a SHA-256 digest; local actions are allowed. Dependency licensing is recorded in
[`THIRD_PARTY.md`](../THIRD_PARTY.md).

Run the focused checks locally in an isolated environment:

```sh
python3 -m venv .venv-ci
.venv-ci/bin/python -m pip install --require-hashes -r tools/ci/requirements.txt
.venv-ci/bin/python -m unittest discover -s tools/ci -p 'test_*.py'
.venv-ci/bin/python tools/ci/check_action_pins.py .github/workflows
actionlint
```

| Action | Version | Commit |
|--------|---------|--------|
| `actions/checkout` | v7.0.1 | `3d3c42e5aac5ba805825da76410c181273ba90b1` |
| `actions/cache/restore`, `actions/cache/save` | v6.1.0 | `55cc8345863c7cc4c66a329aec7e433d2d1c52a9` |
| `actions/upload-artifact` | v7.0.2 | `cf430e030ddbb5b0abf93d22962f4752f3646cd9` |
| actionlint (release binary) | 1.7.12 | SHA-256 `8aca8db96f1b94770f1b0d72b6dddcb1ebb8123cb3712530b08cc387b349a3d8` |
| `actions/setup-node` | v7.1.0 | `949feb2413d6458794dcd2491c4babbbce0c15c1` |
| `actions/upload-pages-artifact` | v5.0.0 | `fc324d3547104276b827a68afc52ff2a11cc49c9` |
| `actions/deploy-pages` | v5.0.1 | `368f82528645a54fb793d4d04e342629a3f51346` |
| `actions/download-artifact` | v8.0.2 | `9000827ccba6bdab643e8b6fd33ac0654aef8333` |
| Node.js (`tools/site/.nvmrc`) | 26.13.0 | Installed by `actions/setup-node` |
| pnpm (`pnpm-linux-x64` release) | 12.16.1 | SHA-256 `565ff81174a14f6f7bd5d84c1b17e51031a80230d370a1fe24be5d16bd02a825` |
| lychee (`x86_64-unknown-linux-gnu` release) | 0.24.2 | SHA-256 `1f4e0ef7f6554a6ed33dd7ac144fb2e1bbed98598e7af973042fc5cd43951c9a` |
| typos (`x86_64-unknown-linux-musl` release) | 1.51.1 | SHA-256 `93c301fd4120ff076e2cc2a6d6a61cab4a4bdb81899287c0938b452e56d1f454` |
| Vale (`Linux_64-bit` release) | 3.25.1 | SHA-256 `4bf5c5176b682b1da0830f471584d3494f1c2e27ee3029e1ad6f6661d4962182` |
| Vale Google style (`Google.zip`) | 0.7.1 | SHA-256 `4b67fca1f2a88595b2a578ab98bbf3017a23af677b04f93e862843f3ea1a9a0b` |

### Protection for `main` and `staging`

The **Protect main** ruleset requires a pull request into `main`. It blocks direct pushes, force pushes and branch
deletion, requires zero approvals and has an empty bypass list. It allows only merge commits, so that each
promoted snapshot remains an ancestor of `main`. Until 1.0 it requires no status check. Before restoring the
`ci-ok` requirement, verify on a test branch that GitHub Actions reports `ci-ok` for pull requests, including
docs-only changes.

The **Protect staging** ruleset requires a pull request into `staging` and blocks force pushes and branch deletion,
with every merge method allowed. Until 1.0 it requires no status check, so a pull request merges after its local
verification while its tier 1 checks still run and report. The pull request's base branch selects the tier for
`ci-ok`.

Before adding `apple-ok` to **Protect main**, verify the check on an ordinary staging pull request,
a promotion pull request, and a `full-ci` pull request with a deliberately failing XCTest. After `apple-ok`
passes on the ordinary staging head, add `full-ci` and verify that the earlier success cannot satisfy the gate
while the simulator jobs are pending. Add an unrelated label to the failing pull request and confirm that
its `apple-ok` check still shows the failure. Add an unrelated label to a passing pull request without
changing its head and confirm that the passing `apple-ok` check still satisfies the ruleset.

For a deliberate history rewrite, the repository administrator adds the **Repository admin** role to the
ruleset bypass list with **Always allow** for the duration of the operation. Remove that entry immediately
afterwards and verify that the ruleset is active on `main` and its bypass list is empty.

Use GitHub's **Report a vulnerability** option for private reports. See the
[security policy](../SECURITY.md#reporting-a-vulnerability) for what to include.

### Code scanning

[`.github/workflows/codeql.yml`](../.github/workflows/codeql.yml) runs CodeQL's advanced setup with the
`security-extended` query suite on every pull request from a branch of this repository, on every push to
`main`, weekly on Monday at 03:41 UTC and on demand from `main`. Pull requests from forks run no analysis, because
their token cannot upload results. Results appear under the repository's code scanning alerts and, for a pull
request, in its CodeQL check. Default token permissions are `contents: read`; only the analysis jobs add
`security-events: write` to upload results.

| Job | What it analyses | When |
|-----|------------------|------|
| **Analyze workflows**, **Analyze JavaScript and TypeScript**, **Analyze Python** | The `actions`, `javascript-typescript` and `python` languages, each without a build. | Pull requests, `main`, weekly and manual runs |
| **Analyze C++ without a build** | The `c-cpp` language with `build-mode: none`, so a pull request needs no vcpkg install or compile. | Pull requests |
| **Analyze C++** | The `c-cpp` language, built manually on `ubuntu-26.04` with GCC 15. | `main`, weekly and manual runs |

Both C++ jobs upload under the category `/language:c-cpp`, so a pull request is compared with the build-traced
analysis of `main`. The build-free extraction resolves fewer types than the traced build, so a pull request can
show an alert that the next `main` run does not confirm. Treat such an alert as a lead, and check it against
the `main` result once the pull request merges.

The C++ job configures the `debug` preset with `LUX_BUILD_UI=ON` before CodeQL starts tracing, so vcpkg
dependencies are installed (or built) untraced. It also sets `CMAKE_CXX_SCAN_FOR_MODULES=OFF`: CMake's C++20
module scanning adds `-fmodules-ts` and `-fdeps-format=p1689r5` to every compile, CodeQL does not support
modules, and with those flags its extractor rejects every translation unit. Lux uses no modules. It then builds every target under the tracer: Umbra, the Penumbra
interface, the desktop port, the UI skeleton, the unit tests and the benchmarks. The `debug` preset is used rather
than `core`, because `core` omits the desktop port and the tests. The build directory lies outside the analysed
source root `src`. The headers vcpkg installs there are not part of the repository, but CodeQL still extracts and
analyses them with each source that includes them. Sources that only CTest compiles
are not analysed: the C++ feature probes, the deliberately invalid build fixtures and the installed-consumer link
probe. The sanitizer canaries, which contain deliberate defects, and the Clang-only libFuzzer target are not built
either.

The job restores, but never saves, the **Linux x64 GCC 15** leg's vcpkg binary cache, computing the same key from
the same triplet, baseline and manifest. A cold cache only makes the job slower. Pushes to `main`, scheduled runs and
manual runs from `main` run it.

#### Cache and checkout hardening

CodeQL's `actions/cache-poisoning` and `actions/untrusted-checkout` queries run against the workflows. Every
vcpkg binary cache is restored with `actions/cache/restore`. Only a push to `main` saves one, through
`actions/cache/save` guarded by `github.event_name == 'push' && github.ref == 'refs/heads/main'`, so a pull
request run can never create or overwrite an entry that `main` restores. Workflows use `pull_request`, never
`pull_request_target`, so a pull request runs with a read-only token and no secrets. Fixed checkout refs
cannot be redirected through a pull request's manifest, and cache keys use only static values, matrix values
and file hashes. The setup-node automatic package-manager cache is disabled.
CodeQL's TRAP and dependency caches are disabled as well.

### Supply-chain scorecard

[`.github/workflows/scorecard.yml`](../.github/workflows/scorecard.yml) runs OpenSSF Scorecard on every push to
`main`, weekly on Tuesday at 04:23 UTC, when the branch protection rules change and on demand from `main`. It
uploads SARIF to code scanning and publishes the results. The workflow keeps read-only permissions at the top level and
adds `security-events: write` and `id-token: write` to its single job. [OpenSSF Scorecard](security/scorecard.md)
records every check with its state, and the [Best Practices answers](security/best-practices.md) record the
evidence for the OpenSSF Best Practices badge.

### Dependency updates

[`.github/dependabot.yml`](../.github/dependabot.yml) checks for updates every Monday at 06:00 UTC. Each
ecosystem's updates are grouped into one pull request, labelled `type:chore` with `area:build` (vcpkg) or
`area:ci` (GitHub Actions). A seven-day cooldown keeps releases out of pull requests until they are a week old.

- **vcpkg** moves `builtin-baseline` to the full commit SHA of the newest vcpkg release tag. Dependabot cannot
  order an untagged baseline commit against release tags, so the configuration ignores tags dated on or before
  the current baseline commit (see [CONTRIBUTING](../CONTRIBUTING.md#dependencies-vcpkg) for raising that
  bound). Update the fixed workflow pins and cache key prefixes to match, apply `full-ci` to run the matrix
  and review the licence of every changed port before merging.
- **GitHub Actions** replaces each full-SHA pin with the full commit SHA of the action's newest release, so
  pins stay immutable and pass the pin check. The pull request's title and description name the releases, which
  is the record of each pin (see **Pinned actions** above).
