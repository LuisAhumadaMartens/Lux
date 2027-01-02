# Android packaging

Lux ships to Android and Google TV as Maven modules built from the same commit as every other package
([ADR-0012](../adr/0012-repository-topology-and-packaging.md), coordinates in
[ADR-0041](../adr/0041-releases-and-package-publication.md)). The Gradle build lives in
[`antumbra/android/`](../../antumbra/android) and compiles Umbra from the root CMake project, so the layer
dependency rule and the vcpkg baseline apply to Android exactly as they do to every other target.

## Modules

| Module | Artefact | Content |
|--------|----------|---------|
| `:core` | `cat.lux:lux-core` | The native library `liblux.so` for every ABI, the Kotlin entry points `cat.lux.core.Lux` and `cat.lux.core.LuxPlayer`, the JNI layer ([Android JNI bindings](android-jni.md)) and the consumer R8 rules |
| `:compose` | `cat.lux:lux-compose` | [Compose UI renderer](android-compose.md); depends on `:core` |
| `:ima` | `cat.lux:lux-ima` | [Google IMA ad provider](../guides/ima-ads-android.md); depends on `:core` and, for this module alone, on the proprietary IMA SDK ([ADR-0014](../adr/0014-dependency-and-licensing-policy.md)) |
| `:session` | `cat.lux:lux-session` | Media session, audio focus and picture-in-picture over Media3; depends on `:core` ([Android system media integration](android-media-session.md)) |
| `:sample` | none | The reference embedder in [`antumbra/apps/android-sample`](../../antumbra/apps/android-sample), built with R8 enabled |

All modules share the version in `antumbra/android/gradle.properties` (`lux.version`), which follows the CMake
project version. Publishing to Maven Central is part of the release process ([ADR-0041](../adr/0041-releases-and-package-publication.md)),
not of this build.

## Build settings

The pinned values are Gradle properties or version-catalogue entries, so CI and a developer machine read the same
numbers.

| Setting | Value | Where |
|---------|-------|-------|
| Android Gradle plugin | 9.5.3 | `gradle/libs.versions.toml` |
| Gradle | 9.9.4, checksum-pinned distribution | `gradle/wrapper/gradle-wrapper.properties` |
| NDK | r29 (29.0.14206865), Clang 21 with libc++ 21, which meets the [ADR-0013](../adr/0013-cpp-language-standard.md) floor | `gradle/libs.versions.toml` |
| `minSdk` | 28, per [ADR-0039](../adr/0039-compatibility-matrix-and-support-tiers.md) | `gradle.properties` |
| ABIs | `arm64-v8a`, `armeabi-v7a`, `x86_64` | `gradle.properties` |
| STL | `c++_static` in the released AAR, `c++_shared` in the debug build | `core/build.gradle.kts` |
| Release native optimisation | `-Oz` with link-time optimisation, with debug information for symbol files | `core/build.gradle.kts` |

The released AAR links the C++ runtime into `liblux.so`. The NDK guide to
[C++ library support](https://developer.android.com/ndk/guides/cpp-support) says that JNI libraries distributed in an
AAR must not use the shared runtime, because an app can package only one `libc++_shared.so` and it may not be the one
the library was built against. Static linking is safe under the conditions in the
[guidance for middleware vendors](https://developer.android.com/ndk/guides/middleware-vendors), which `liblux.so`
meets: it is the only native library in the AAR, it exposes no C++ interface, and its version script
(`core/src/main/cpp/liblux.map`) exports `JNI_OnLoad` alone, so no `std::` object crosses its boundary. CI checks the
exported symbols and that the AAR carries no `libc++_shared.so`. The linker also keeps only the parts of the runtime
that Lux calls.

The debug build also holds the libraries of the instrumented decoder tests. More than one native library in a process
needs the shared runtime, so that variant uses `c++_shared`.

The release libraries are optimised for size, as the WebAssembly modules are, and the linker folds identical code
(`--icf=safe`). Decoding stays with the platform, so the native code that the AAR carries is demuxing, scheduling and
bindings, where download size matters more than the last few per cent of speed. The `CMAKE_*_FLAGS_RELWITHDEBINFO`
arguments cover the Umbra libraries as well as the JNI layer, and turn on link-time optimisation for both; vcpkg builds
the dependencies with its own flags.

## How the native build works

`externalNativeBuild` points AGP at the repository's root `CMakeLists.txt`, with `LUX_PORT=android`, and builds the
`lux_android_jni` target. The target links `umbra::c_api` and the [Android port](android-port.md); the JNI bindings
are described in [Android JNI bindings](android-jni.md). Bionic's `iconv` has no Shift JIS or GB18030
tables, so the subtitle charset converter for Android declines every conversion until the Android port supplies an ICU4J
backed one. The build sets
`CMAKE_CXX_SCAN_FOR_MODULES=OFF`, as the host presets do: the project uses no C++ modules, and CMake's module scan would
otherwise try to build a standard-library module from the host's libstdc++ headers under the NDK compiler.

The CMake toolchain file [`cmake/toolchains/android-vcpkg.cmake`](../../cmake/toolchains/android-vcpkg.cmake)
chain-loads the NDK toolchain through vcpkg and picks the vcpkg triplet from the ABI that AGP asks for:

| ABI | vcpkg triplet |
|-----|---------------|
| `arm64-v8a` | `arm64-android` |
| `armeabi-v7a` | `arm-neon-android` |
| `x86_64` | `x64-android` |

## Building locally

You need JDK 17 or later, the Android SDK with platform 36 and the pinned NDK, CMake 4.4 or later with Ninja, and
a vcpkg checkout at the baseline in `vcpkg.json`.

```sh
export VCPKG_ROOT=/path/to/vcpkg
export ANDROID_NDK_HOME=$ANDROID_HOME/ndk/29.0.14206865
mkdir -p ~/lux-cmake/bin
ln -sf "$(command -v cmake)" ~/lux-cmake/bin/cmake
ln -sf "$(command -v ninja)" ~/lux-cmake/bin/ninja
printf 'sdk.dir=%s\ncmake.dir=%s\n' "$ANDROID_HOME" ~/lux-cmake > antumbra/android/local.properties
cd antumbra/android
./gradlew assembleRelease
```

`local.properties` is not committed. `cmake.dir` is needed because the Android SDK ships an older CMake than the
root project requires.

The repository does not hold `gradle/wrapper/gradle-wrapper.jar`, because a committed binary fails the OpenSSF
Scorecard `Binary-Artifacts` check. `./gradlew` creates the jar on first use by running
`tools/android/bootstrap_gradle_wrapper.py`, which downloads the Gradle distribution named in
`gradle-wrapper.properties`, refuses it unless it matches `distributionSha256Sum`, and generates the jar with the
distribution's own `wrapper` task. The distribution is cached under `$GRADLE_USER_HOME/lux-wrapper-bootstrap`, and
the jar is ignored by Git. On Windows, run the script with Python once before `gradlew.bat`.

## 16 KB page sizes

Android 15 and later devices can use 16 KB memory pages. The build does not trust the toolchain to produce
compatible libraries:

- `liblux.so` links with `-Wl,-z,max-page-size=16384` explicitly, and CMake sets
  `ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON`.
- CI runs `tools/android/check_elf_alignment.py` on the core AAR. It requires `liblux.so` for every ABI and checks the alignment and congruence of every `PT_LOAD` segment in every
  packaged library. Only 64-bit devices use 16 KB pages, so 32-bit libraries need 4 KB alignment, and 64-bit
  libraries need 16 KB.
- CI then links a library for 4 KB pages with the pinned NDK and checks that the same tool rejects it, so a
  broken checker cannot pass silently.
- The smoke test below runs on an emulator image with a 16 KB page size and asserts `getconf PAGE_SIZE` reports
  16384 before it loads the library.

```sh
python3 tools/android/check_elf_alignment.py path/to/lux-core-release.aar \
  --abi arm64-v8a --abi armeabi-v7a --abi x86_64 \
  --library liblux.so
```

## Consumer R8 rules

`core/consumer-rules.pro` is packaged into the AAR. It keeps every `native` method name under `cat.lux`, the `LuxNative` class, the `LuxException(int)` constructor, the methods of
`LuxAdTimeMappingAdapter` that native code calls and the
public `Lux.apiVersion()` entry point, so an app that shrinks with R8 still resolves its JNI symbols.

## Continuous integration

[`android.yml`](../../.github/workflows/android.yml) runs on Ubuntu with the runner's preinstalled Android SDK:

| Job | What it checks |
|-----|----------------|
| `gate` | Decides from the changed paths whether the Android jobs run; `main`, the schedule and the `full-ci` label always run them |
| `android-aar` | `./gradlew assembleRelease` for every module and ABI, the layer dependency check on the link graph of each ABI, the alignment check and its negative case, the Kotlin unit tests and public API check, and an upload of the AARs and both sample APKs |
| `android-smoke` | Installs the R8-minified sample app on a 16 KB page-size emulator, checks the C API version reported by `liblux.so` and looks for the playback and preset controls |
| `android-test-build` | Cross-compiles the native Umbra tests for x86_64 with the pinned NDK and builds the instrumented test packages of `:core`, `:compose` and `:ima`, then uploads them as the emulator inputs |
| `android-emulator` | Runs the native and instrumented tests on every image in the matrix below, and publishes logcat, a screenshot and the test reports when a leg fails. A tier 3 job: it runs on pushes to `main`, on the schedule and on manual dispatch, never on a pull request |
| `android-sample-emulator` | Runs the sample picker lifecycle instrumentation tests on a phone API 36 emulator when a pull request changes the Android sample app |
| `android-ok` | Summarises the results against the gate, so a skipped job passes only when the gate skipped it |

Engine changes (`umbra/`, `penumbra/interface/`, `cmake/`, `vcpkg.json`) also run these jobs, because a portable
engine change can break the Android build. Requiring `android-ok` in the branch ruleset is a maintainer step, as
for `apple-ok` in [process.md](../process.md).

Gradle's distribution and downloaded dependencies share each build job's vcpkg cache, which only `main` saves.
The cache key holds one hash of the vcpkg inputs and another of the Gradle files. A branch that changes only Gradle
files restores the newest cache of the same job and vcpkg inputs, so it downloads only what it adds. Maven Central
limits how fast shared runners may download, so both build jobs run Gradle through `tools/android/retry_gradle.py`.
It repeats a build that failed with HTTP 429 or a server error after 30, 60, 120 and 240 seconds. Other failures
end the job at once.

The NDK is not cached, because the runner image already carries the pinned version and `sdkmanager` installs it
when it does not. AVD snapshots are not cached: six emulator images would crowd the other caches out of the
repository's 10 GB allowance, so each leg boots cold.

The workflow uses the Android SDK and NDK only on GitHub's runners. They are not installed on development Macs.

## Emulator tests

`android-emulator` boots each emulator image on a Linux runner with KVM and runs two kinds of test on it. Emulator
decoders are software-only, so checks that need a hardware decoder belong to the reference-device runs, not here.

| Leg | System image | Page size |
|-----|--------------|-----------|
| `phone-api28` | `android-28;google_apis;x86_64`, the `minSdk` floor | 4 KB |
| `phone-api36` | `android-36;google_apis;x86_64`, the latest level | 4 KB |
| `phone-16kb-api36` | `android-36;google_apis_ps16k;x86_64` | 16 KB |
| `android-tv-api36` | `android-36;android-tv;x86_64` | 4 KB |
| `google-tv-api36` | `android-36;google-tv;x86_64` | 4 KB |
| `atd-api36` | `android-36;aosp_atd;x86_64`, the headless image for fast runs | 4 KB |

Android TV images older than API 36 exist only for 32-bit x86, which the AAR does not build, so the TV legs run at
API 36 only. Each leg asserts the page size it expects before running any test, and runs none if the assertion fails.
`emulator_tests.py page-size` reads it from `/proc/self/auxv` on the device, because the API 28 image has no
`getconf`.

- **Native tests.** `lux_android_base_tests` and `lux_android_settings_tests` are built from the Umbra base and
  settings test sources by [`test/android/CMakeLists.txt`](../../test/android/CMakeLists.txt), which the root
  project adds instead of `test/` when it is configured for Android. They are not registered with CTest, because
  CTest cannot run them on the host. `tools/android/emulator_tests.py native` pushes each binary and
  `libc++_shared.so` to `/data/local/tmp`, runs it with `--gtest_output=xml`, pulls the XML report and prints one
  line per test. A binary that crashes or writes no report fails the leg, and so does a run in which no test ran.
  Tests that read fixture files from the source tree (the X.509 and timestamp token tests) are left out, because
  the files are not on the device.
- **Instrumented tests.** The tests in `core/src/androidTest` run through `am instrument`. `LuxLibraryTest` checks
  that the packaged library loads, reports the C API version and runs on the emulated ABI, and
  `LuxPlayerBindingsTest` covers the [JNI bindings](android-jni.md). `emulator_tests.py instrumented` turns CheckJNI
  on before the run and parses the raw instrumentation output, so a CheckJNI abort, any other crashed process, an
  unfinished run and an empty run all fail.
  The tests in `compose/src/androidTest` run the same way, as a second package. `LuxPlayerChromeTest` drives the
  [Compose renderer](android-compose.md) from fixed view models and `LuxPlayerViewTest` drives it from the native
  state machine.
- **IMA tests.** `ima/src/androidTest` plays single, skippable, VMAP and wrapper responses that the test itself
  serves. The IMA SDK loads its own code from Google, so these tests need the emulator to reach the network. Build
  their APK with `./gradlew -Plux.imaEmulatorTests=true :ima:assembleDebugAndroidTest` from `antumbra/android`.
  This property enables core library desugaring for the test APK and disables the IMA release variant for that build.

When a leg fails, it uploads logcat, a screenshot, the emulator log and the test reports as
`android-emulator-<leg>-reports`. A failed smoke test uploads `android-smoke-reports` in the same way.

### Failures that are not the change's fault

A failing test and a lost emulator are reported differently, and each known cause of a spurious failure has a
guard:

- **`adbd` restarts after boot.** Android sets `sys.boot_completed` and then restarts `adbd` while the framework
  settles, which drops the `adb` connection for a moment. `emulator_tests.py wait-ready` therefore waits until the
  device has been booted and reachable, with the same `adbd` process, for ten seconds.
- **A lost emulator.** When `adb` reports that the device is gone, or `adbd` is not the process it was when the step
  started, the runner waits for the device and runs the step once more, with an `Emulator lost` warning. A second
  loss ends the step with status 3 and an `Emulator lost` error. A recorded test failure is never run again, and a
  crashed app or native binary on a device that stayed connected is a test failure.
- **Audio right after install.** `system_server` tells `audioserver` about a new package asynchronously, so on a
  busy emulator the first `AudioTrack` of a freshly installed test package can be refused with `unknown uid`. Tests
  that play audio call `awaitAudioOutput` before they assert anything.
- **Frames dropped by a slow consumer.** A surface may drop the frames that its consumer has not taken. The video
  harness releases the next frame after the `ImageReader` took the last one, or after 500 ms if it has not, so a busy
  emulator slows the test down and a frame that never arrives still fails the image count.

To check that a failing test is reported, run the workflow by hand with `failure_drill` set:

```sh
gh workflow run android.yml --ref <branch> -f failure_drill=true
```

Every leg then also runs `lux_android_canary_tests`, which fails on purpose. A drill passes when every leg and
`android-ok` fail and each leg's artefact holds the logcat and the failing report. Run it from a branch whose head
commit no pull request shares, so that the expected failures do not appear on a pull request.

To add a native test, add its sources to a target in `test/android/CMakeLists.txt`, add the target to
`lux_android_native_tests` and pass its binary with `--binary` in the workflow. The matrix and the page-size
expectations are checked by `tools/ci/test_workflow.py`.

## Layer dependency check

The `lux_android_jni` target has its own scope in `tools/layering/allowlist.json`: it may link `umbra::c_api`
directly and nothing else. Umbra targets keep their existing scope, so a platform library reaching Umbra through
the Android build fails the same check as on desktop. CMake writes `layering/link-graph-<CONFIG>.tsv` into each
ABI's build directory and CI runs the checker on all of them.

## Size budget

The `android-aar` job fails when `lux-core-release.aar` exceeds the `size-android-aar` limit in `perf/budgets.yaml`.
[Performance budgets](performance-budgets.md#android-aar-size) records the baseline and the headroom.
The job runs the Kotlin unit tests and the API check before this limit, so an oversized AAR does not hide their results.

## What is not here yet

- JNI bindings for the UI theme sections; see [Android JNI bindings](android-jni.md).
- Publishing to Maven Central.

## Android and Google TV reference sample

The `:sample:assembleRelease` task builds two APKs under `antumbra/apps/android-sample/build/outputs/apk/`.
`mobile/release/android-sample-mobile-release.apk` is for phones and tablets, with package ID `cat.lux.sample`.
`tv/release/android-sample-tv-release.apk` is for Google TV, with package ID `cat.lux.sample.tv`.
Both use the same sample activity and package the [web demo catalogue](../apps/web-demo.md), including the hosted
marker streams. Open **Lux sample** from the launcher and enter a stream URL or choose **Presets**. On Google TV, use
the remote to navigate the TV layout.

**Open file** picks a video or audio document with the system picker, and **Add subtitles** picks a subtitle file for
what is playing. Each activity copies its documents into a private cache subdirectory and passes the `file` URLs to the
SDK, so a large video takes time and storage to copy. A newer selection of the same kind or a new source supersedes an
outstanding copy. Returning from the picker resumes its original source if it had been playing and the request is still
current. If Android recreates the activity while a media choice is pending, the new activity can open the selected file.
The activity discards superseded copies and copies whose subtitle attachment fails. It keeps media copies until
the player closes and removes its own cache subdirectory once any outstanding copies finish. A device without a document
picker, as many Google TV devices are, reports that it has none. Sideloaded tracks load and report their active cues.
#192 tracks drawing those cues in the Compose player.

**Settings** lists the keys from the generated Kotlin settings catalogue. Select a key to see its current value, enter a
new value, or reset it. **Statistics** reads a snapshot from the player. The host uses the [Compose renderer](android-compose.md)
and public Kotlin SDK calls to load streams, attach the video surface, and handle fullscreen. The Android tooling tests
enforce the sample's SDK import boundary. The packaging workflow uploads both APKs and launches the mobile release APK.
On the Google TV emulator it launches the TV debug APK using the television launcher entry. Remote keys move focus
through the toolbar in both directions, open the preset chooser and statistics dialog, and return focus to the invoking
button after Back. Selecting a preset with the remote enters fullscreen. Back restores focus to **Presets** and leaves
the selected URL in the stream field.

The Google TV launcher assets use a 160 × 90 dp banner and an 80 × 80 dp icon, matching the
[TV app quality checklist](https://developer.android.com/docs/quality-guidelines/tv-app-quality) pixel sizes at xhdpi.
Both use the Lux wordmark generated from `tools/site/branding/wordmark.json`.

[Issue #196](https://github.com/LuisAhumadaMartens/Lux/issues/196) tracks the native IMA provider.
