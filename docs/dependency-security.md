# Dependency security

Lux uses third-party software to build and to process untrusted media and network
input. Dependency review includes build-time tools as well as shipped libraries.
Version and licence information must come from the resolved dependencies, not
only the top-level manifests: platform features and host tools can change the
dependency graph.

## Inventory and scans

The dependency scan workflow runs on a schedule, on changes to its dependency
inputs, and on matching pull requests labelled `full-ci`.
It downloads a version-pinned OSV-Scanner binary and verifies its checksum before
use. The workflow retains its CycloneDX inventory and raw scan results as an
artefact. Scan errors and high, critical, or unscored findings fail the job.

The lockfile scan covers the design npm lockfile, the site pnpm lockfile, and
the CI Python requirements. The registry-backed licence inventory retains
its evidence and an enriched CycloneDX file; missing or inconsistent metadata
fails the job rather than implying a known licence. A separate coverage job
inventories action pins, pinned tools, and the Swift manifest, and
attempts an OSV scan of action commits and of the tools that have an OSV
package: typos, lychee, Vale, pnpm, OSV-Scanner, actionlint, the Kotlin
compiler and the Emscripten SDK manager commit. It lists every coverage gap in
the inventory.

`tools/ci/dependency_tools.json` holds one policy for every pinned tool, whether
the pin sits in a workflow or in a version file. Its advisory entry lists the
OSV packages to match, or names a reason why no advisory source exists. Its
provenance entry names the SHA-256 digests that the workflow or the download
script must declare beside the version, or names a reason why the download has
no digest in this repository. The inventory fails on a pinned tool without a
policy, on a policy for a tool that is no longer pinned, and on a missing or
malformed digest. A tool with no advisory source or no verified download is
reported as a notice that carries its reason. A gap listed in
`tools/ci/dependency_coverage_gaps.json` with the open issue that closes it is
reported as a warning naming that issue; any other gap fails the job, and so does
an entry for a gap the job no longer reports. When the work closes a gap, remove
its entry in the same change. The native job installs the macOS arm64 desktop and
test dependencies, checks source archives against the vcpkg SPDX checksums,
and scans verified upstream commits. It fails on unresolved provenance as well
as findings. For the vcpkg Make helper, the scan checks the GNU release
archive against the recipe checksum. It matches the two installed wrappers
and the triplet discovery script to pinned Automake and GNU config commits.
For immutable GitHub release assets, it checks both the recipe checksum and the
publisher's asset digest before scanning the release tag's commit.

The job also scans the commits of Git submodules that a source tree records, even though a source archive does not carry
their files. It leaves one out only when both of these hold: the checksum-verified archive has no file under the
submodule path, and another installed port of the same triplet supplies that repository. The port then cannot build the
recorded commit, and the copy it links is scanned at the version of the supplying port. `woff2` and its `brotli`
submodule are such a case. `provenance.json` lists every submodule left out under `replaced_submodules`, with the ports
that supply it. Every other submodule is scanned, and a finding on one needs a fix or an exemption.

On pushes, schedules and manual runs, a separate authenticated GHSA audit
matches every pinned action against the GitHub advisories for its repository.
For an advisory with a first patched version, the audit resolves that release
tag and asks GitHub whether the pinned commit is identical to it or ahead of
it, so the answer follows the commit rather than the tags that exist today.
Where the history cannot decide (for example a fix released on another
branch), the audit falls back to the version of the unique stable tag at the
pinned commit, a time-bound observation that the report labels as such. A
commit that matches an advisory, an advisory that neither method decides, and
a version range that disagrees with the commit ancestry each fail the audit
and appear in the audit artefact. Tool versions are matched by version range
for supported mappings and are reported without gating on severity. Emscripten
and Doxygen have no supported GHSA ecosystem mapping; LLVM, Kotlin, Google
style, Node.js and Java inventory entries are also not mapped by this audit.
Consult the audit artefact and other advisory sources; this is not complete
tool coverage.

The cross-triplet jobs install the core Apple iOS and tvOS device and simulator
slices, Linux x64 desktop with tests, Windows x64 clang-cl with tests, and both
WASM variants with tests. An extended matrix runs weekly, on dependency-input
pushes, manual runs and `full-ci` pull requests. It adds macOS x64 desktop with
patent-free FFmpeg, macOS arm64 ASan desktop, Linux arm64 desktop, Linux x64
ASan decoder fuzzing, Linux x64 TSan desktop and Windows x64 desktop. Desktop
and fuzz configurations also enable tests.
Each records a vcpkg dry-run plan, compares its package versions with the
installed target and host closure and its selected port features with status,
inventories the installed SPDX metadata,
and attempts to verify and scan upstream commits. The plan is not evidence of
installed source or licences, and unsupported or unverifiable source remains
unscanned. Git commit scan inputs are deduplicated within each installed
closure, but independently installed triplets are not presumed to have the
same sources or licences. Ordinary pull requests do not run these jobs.
Provenance checks send the workflow's read-only token to the GitHub API on every
event, and wait out short rate limits using `Retry-After` or `X-RateLimit-Reset`.
API lookups and source downloads that answer 429, 502, 503 or 504 without saying
how long to wait are retried after 5, 10, 20 and 40 seconds. A source that still
cannot be fetched stays unscanned.
When a pull request run is still rate limited, the lookup reports
`rate limited` instead of `unscanned`, writes `rate_limited=true` to the step
output, and the commit scan for that closure is skipped, so the rate limit alone
does not fail the pull request. Any other unresolved source still fails the job.
Runs on `main` and on the schedule never tolerate a rate limit. Every triplet, host triplet and manifest feature set that CI
builds has a row in the scan matrix, or a row whose feature set contains it. The
patent-free FFmpeg variant is the exception to containment, because it changes
the FFmpeg closure, so it has its own rows on Linux x64 and macOS x64.
`tools/ci/test_dependency_scan_matrix.py` lists the configurations that CI builds
and fails when a workflow names a triplet that the list lacks, when a CMake
preset needs features that no listed configuration has, or when a listed
configuration has no matching scan row. Add the configuration and its scan row
together. Configurations that no workflow builds, for example non-sanitised
decoder fuzzing, are not scanned.

The `project-sbom` job joins the inventories into one CycloneDX 1.6 file,
`lux-project.cdx.json`, in the `dependency-project-sbom` artefact. It combines
the licence-enriched lockfile components, the installed vcpkg ports of every
triplet whose inventory the run produced, the pinned GitHub Actions, the pinned
tools and the Swift consumer package. Each vcpkg port is a separate component
per triplet and carries its triplet, features and licence expression; the
`lux:vcpkg-inventory` metadata properties list the closures the file covers, so
a triplet that did not run is visible as absent. The job fails when a lockfile
package has no licence, when two inventories disagree about one port's licence,
when a component reference repeats, or when the Swift package declares an
external dependency, because those are not yet inventoried. Pinned tools and
actions record `NOASSERTION` as their licence. This is a CI inventory of the
build inputs. It is not the per-artefact SPDX SBOM that ADR-0014 assigns to the
release pipeline (D-34), and it is only as complete as the triplets in the run.

The WebAssembly workflow pins the Emscripten SDK manager to a release commit
and verifies its archive checksum. Update both manager pins when changing the
SDK version in `cmake/emsdk-version.txt`.

To inspect an existing native build, run
`python3 tools/ci/dependency_inventory.py --swift <swift-dump.json> --installed build/debug/vcpkg_installed --output <inventory.json>`.
Generate the Swift dump using
`swift package --package-path tools/apple/swiftpm-consumer dump-package`.
The inventory reports native versions and licences from the installed vcpkg
status and SPDX files; one build does not cover every triplet.

Dependabot has no Swift entry. The consumer package declares no external
dependencies and its binary target is built in CI, so Dependabot cannot resolve
the package and the update job fails.

## Review

Check advisory aliases and fixed version ranges against the exact resolved
version. Consult OSV, GitHub advisories, and the National Vulnerability
Database; an absence of results in one database does not establish that a
dependency is unaffected. Review severity and whether the vulnerable code is
present and reachable in the relevant build. Prefer upgrading to a fixed version
and validating the supported configurations over suppressing a finding.

Record the evidence and scope of each exception against a specific advisory and
dependency version. An exception is not a permanent
allow-list: review it when the dependency, build configuration, or advisory
changes, and remove it when it no longer applies. Do not treat an unverified
finding as not affected.

## Exemptions

The scan reads `tools/ci/dependency_exemptions.json`. Each entry specifies the
ecosystem, package name, exact version, advisory ID, reason, and expiry date.
The reason must describe the evidence for the decision. Expired, duplicate, or
malformed entries fail the scan. Use the ID reported by the scanner and review
exceptions in the same way as other security-sensitive changes.
The native commit scan instead uses `tools/ci/dependency_native_exemptions.json`.
Entries must identify the upstream commit, advisory, port, installed version,
triplet and exact feature set, with a reason, evidence and expiry. The same
source commit can be used by different ports and configurations; a finding is
exempt only when every applicable use is covered.
