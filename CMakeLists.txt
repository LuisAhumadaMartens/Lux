cmake_minimum_required(VERSION 4.4)

option(LUX_BUILD_TESTS "Build Lux tests" ON)
option(LUX_FFMPEG_PATENT_DECODERS
  "Build FFmpeg patent-pool-covered software decoders" ON)
option(LUX_FUZZING
  "Build libFuzzer executables and fuzz smoke tests (upstream Clang)" OFF)
option(LUX_COVERAGE
  "Instrument Lux targets for LLVM source-based code coverage (Clang)" OFF)
set(LUX_PORT desktop CACHE STRING
  "Selected Penumbra port: desktop, apple, android, or none for the portable core only")
set_property(CACHE LUX_PORT PROPERTY STRINGS desktop apple android none)
option(LUX_THEME_RUNTIME_LOADER
  "Link the theme parser and validator so a UI can load themes at run time" OFF)
option(LUX_THEME_SIGNATURES
  "Verify the Sigstore signature of a theme registered at run time" OFF)
set(LUX_THEME_TRUST_SNAPSHOT
  "${CMAKE_CURRENT_SOURCE_DIR}/umbra/theme/trust/test-snapshot.json"
  CACHE FILEPATH "Trust snapshot that the build embeds for theme signatures")
if(LUX_THEME_SIGNATURES AND NOT LUX_THEME_RUNTIME_LOADER)
  message(FATAL_ERROR
    "LUX_THEME_SIGNATURES needs LUX_THEME_RUNTIME_LOADER: only a theme "
    "registered at run time carries a signature.")
endif()
get_filename_component(_lux_toolchain "${CMAKE_TOOLCHAIN_FILE}" NAME)
get_filename_component(_lux_chainload_toolchain
  "${VCPKG_CHAINLOAD_TOOLCHAIN_FILE}" NAME)
if(LUX_PORT STREQUAL "desktop" OR LUX_FUZZING OR
   (LUX_THEME_RUNTIME_LOADER AND
    NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten" AND
    NOT VCPKG_TARGET_TRIPLET MATCHES "-emscripten$" AND
    NOT _lux_toolchain STREQUAL "Emscripten.cmake" AND
    NOT _lux_chainload_toolchain STREQUAL "Emscripten.cmake"))
  set(_lux_theme_fonts_default ON)
else()
  set(_lux_theme_fonts_default OFF)
endif()
option(LUX_THEME_FONTS
  "Link the OpenType Sanitizer so the player registers fonts from runtime themes"
  ${_lux_theme_fonts_default})
option(LUX_BUILD_APPLE_XCFRAMEWORK
  "Build Apple XCFramework slices from the portable engine" OFF)
set(LUX_APPLE_SLICES
  "ios-arm64;ios-simulator-arm64;tvos-arm64;tvos-simulator-arm64"
  CACHE STRING "Apple XCFramework slices to build")
option(LUX_APPLE_CATALYST "Include the Mac Catalyst slice" OFF)
option(LUX_ANDROID_NETWORK_TESTS
  "Build the instrumented tests of the Android HTTP transport" OFF)
if(LUX_ANDROID_NETWORK_TESTS)
  list(APPEND VCPKG_MANIFEST_FEATURES tests)
endif()
if(LUX_BUILD_TESTS)
  list(APPEND VCPKG_MANIFEST_FEATURES tests)
  if(LUX_FUZZING)
    list(APPEND VCPKG_MANIFEST_FEATURES port-fuzz)
  endif()
endif()
if(LUX_THEME_FONTS OR LUX_FUZZING)
  list(APPEND VCPKG_MANIFEST_FEATURES theme-fonts)
endif()
if(LUX_PORT STREQUAL "desktop")
  list(APPEND VCPKG_MANIFEST_FEATURES desktop)
  if(NOT LUX_FFMPEG_PATENT_DECODERS)
    list(APPEND VCPKG_MANIFEST_FEATURES patent-free-ffmpeg)
  endif()
endif()

project(Lux VERSION 0.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(_lux_ci OFF)
if(DEFINED ENV{CI} AND NOT "$ENV{CI}" STREQUAL ""
    AND NOT "$ENV{CI}" STREQUAL "false" AND NOT "$ENV{CI}" STREQUAL "0")
  set(_lux_ci ON)
endif()
option(LUX_WARNINGS_AS_ERRORS "Treat Lux warnings as errors" ${_lux_ci})
option(LUX_BUILD_UI "Build the opt-in headless UI module skeleton" OFF)
option(LUX_BUILD_ADS "Build the opt-in ad scheduling module" OFF)
set(LUX_SANITIZER none CACHE STRING "Sanitizer: none, address (with UBSan), or thread")
set_property(CACHE LUX_SANITIZER PROPERTY STRINGS none address thread)
option(LUX_SANITIZER_CANARIES
  "Build deliberate sanitizer-failure canaries for CI validation" OFF)
option(LUX_CONFORMANCE_ASSETS
  "Run the conformance asset checks, which fetch or generate media on demand" OFF)
option(LUX_CONFORMANCE_LONG_TESTS
  "Run the ten-minute playback evidence tests with conformance assets enabled" OFF)
option(LUX_FUZZ_CANARIES
  "Build deliberate fuzzing-failure canaries for CI validation" OFF)
set(LUX_FUZZ_RUNS 100000 CACHE STRING
  "libFuzzer -runs budget of each fuzz smoke test")
set(LUX_FUZZ_SEED 1 CACHE STRING
  "libFuzzer -seed of each fuzz smoke test")
set(LUX_FUZZ_RSS_LIMIT_MB 2048 CACHE STRING
  "libFuzzer -rss_limit_mb of each fuzz smoke test")
set(LUX_FUZZ_TIMEOUT 10 CACHE STRING
  "libFuzzer -timeout in seconds of each fuzz smoke test")
set(LUX_FUZZ_MAX_TOTAL_TIME 300 CACHE STRING
  "libFuzzer -max_total_time in seconds of each fuzz smoke test")

if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Darwin|Linux|iOS|tvOS|Emscripten|Windows|Android)$")
  message(FATAL_ERROR "Unsupported CMake system: ${CMAKE_SYSTEM_NAME}.")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  if(LUX_PORT STREQUAL "desktop")
    message(FATAL_ERROR
      "Windows builds the engine only: configure with LUX_PORT=none "
      "(ADR-0031 has no Windows port yet).")
  endif()
  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
      OR NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    message(FATAL_ERROR
      "Windows builds use clang-cl with the MSVC STL (ADR-0031), not "
      "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER}.")
  endif()
  if(NOT LUX_SANITIZER STREQUAL "none")
    message(FATAL_ERROR
      "Sanitizers are not wired for Windows builds yet; ADR-0031 allows at "
      "most AddressSanitizer there.")
  endif()
endif()
if(NOT LUX_PORT MATCHES "^(desktop|apple|android|none)$")
  message(FATAL_ERROR
    "Only LUX_PORT=desktop, apple, android, or none is supported.")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Android" AND NOT LUX_PORT MATCHES "^(android|none)$")
  message(FATAL_ERROR
    "Android builds need LUX_PORT=android, or none for the engine alone.")
endif()
if(LUX_PORT STREQUAL "android" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Android")
  message(FATAL_ERROR "LUX_PORT=android requires an Android toolchain.")
endif()
if(LUX_PORT STREQUAL "apple" AND NOT APPLE)
  message(FATAL_ERROR "LUX_PORT=apple requires an Apple platform.")
endif()
if(NOT LUX_SANITIZER MATCHES "^(none|address|thread)$")
  message(FATAL_ERROR "Unsupported LUX_SANITIZER: ${LUX_SANITIZER}")
endif()
if(LUX_SANITIZER_CANARIES AND NOT LUX_BUILD_TESTS)
  message(FATAL_ERROR "LUX_SANITIZER_CANARIES requires LUX_BUILD_TESTS=ON.")
endif()
if(LUX_CONFORMANCE_ASSETS AND NOT LUX_BUILD_TESTS)
  message(FATAL_ERROR "LUX_CONFORMANCE_ASSETS requires LUX_BUILD_TESTS=ON.")
endif()
if(LUX_SANITIZER_CANARIES AND LUX_SANITIZER STREQUAL "none")
  message(FATAL_ERROR
    "LUX_SANITIZER_CANARIES requires LUX_SANITIZER=address or thread.")
endif()
if(LUX_FUZZING AND NOT LUX_BUILD_TESTS)
  message(FATAL_ERROR "LUX_FUZZING requires LUX_BUILD_TESTS=ON.")
endif()
if(LUX_FUZZING AND NOT LUX_SANITIZER STREQUAL "address")
  message(FATAL_ERROR "LUX_FUZZING requires LUX_SANITIZER=address.")
endif()
if(LUX_COVERAGE AND LUX_FUZZING)
  message(FATAL_ERROR
    "LUX_COVERAGE is for the regular test suites; the fuzz build is already instrumented.")
endif()
if(LUX_COVERAGE AND NOT LUX_BUILD_TESTS)
  message(FATAL_ERROR "LUX_COVERAGE requires LUX_BUILD_TESTS=ON.")
endif()
if(LUX_FUZZ_CANARIES AND NOT LUX_FUZZING)
  message(FATAL_ERROR "LUX_FUZZ_CANARIES requires LUX_FUZZING=ON.")
endif()

include(cmake/LuxToolchain.cmake)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/emsdk-version.txt"
  LUX_EMSDK_VERSION LIMIT_COUNT 1)
lux_check_toolchain()

find_package(absl CONFIG REQUIRED)
find_package(SheenBidi CONFIG REQUIRED)
find_package(libunibreak CONFIG REQUIRED)
if(NOT DEFINED absl_VERSION OR absl_VERSION STREQUAL "")
  message(FATAL_ERROR
    "The Abseil package must report its version so Lux can export an exact ABI dependency.")
endif()
set(LUX_ABSL_VERSION "${absl_VERSION}")
if(LUX_PORT STREQUAL "desktop")
  set(LUX_PORT_DESKTOP ON)
else()
  set(LUX_PORT_DESKTOP OFF)
endif()
if(LUX_PORT_DESKTOP OR LUX_THEME_FONTS OR LUX_FUZZING)
  find_package(ots CONFIG REQUIRED)
endif()
find_package(Threads REQUIRED)

if(LUX_BUILD_TESTS)
  enable_testing()
  find_package(GTest CONFIG REQUIRED)
  find_package(benchmark CONFIG REQUIRED)
  include(GoogleTest)
endif()
if(LUX_ANDROID_NETWORK_TESTS)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Android" OR LUX_BUILD_TESTS)
    message(FATAL_ERROR
      "LUX_ANDROID_NETWORK_TESTS requires Android and LUX_BUILD_TESTS=OFF.")
  endif()
  find_package(GTest CONFIG REQUIRED)
endif()

include(cmake/LuxTargetOptions.cmake)
include(cmake/LuxFuzz.cmake)
if(LUX_BUILD_TESTS)
  include(cmake/LuxTesting.cmake)
  lux_setup_fuzzing()
endif()
add_subdirectory(penumbra/interface)
add_subdirectory(penumbra/subtitle_charset)
add_subdirectory(penumbra/protocol)
add_subdirectory(penumbra/reference_player)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
  add_subdirectory(penumbra/http_stream)
endif()
add_subdirectory(penumbra/web/mse)
add_subdirectory(penumbra/web/port)
add_subdirectory(penumbra/web/webcodecs)
if(CMAKE_SYSTEM_NAME STREQUAL "Android" OR
    (LUX_BUILD_TESTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten"))
  add_subdirectory(penumbra/android)
  add_subdirectory(penumbra/android/capability)
  add_subdirectory(penumbra/android/captions)
  add_subdirectory(penumbra/android/video)
  add_subdirectory(penumbra/android/audio)
  add_subdirectory(penumbra/android/port)
endif()
if(LUX_PORT STREQUAL "desktop")
  add_subdirectory(penumbra/desktop)
elseif(LUX_PORT STREQUAL "apple")
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 23)
  set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
  set(CMAKE_OBJCXX_EXTENSIONS OFF)
  add_subdirectory(penumbra/apple)
endif()
add_subdirectory(umbra/base)
add_subdirectory(umbra/drm)
add_subdirectory(umbra/settings)
include(cmake/LuxThemes.cmake)
if(DEFINED LUX_THEMES)
  set(_lux_themes_given TRUE)
else()
  set(_lux_themes_given FALSE)
endif()
lux_select_theme_folders(LUX_THEME_FOLDERS ${_lux_themes_given} "${LUX_THEMES}")
lux_require_themes("${LUX_THEME_FOLDERS}" ${LUX_BUILD_UI})
add_subdirectory(umbra/theme)
add_subdirectory(umbra/pipeline)
add_subdirectory(umbra/source)
add_subdirectory(umbra/codec)
if(LUX_FUZZING)
  add_subdirectory(penumbra/desktop/decoder_fuzz)
  if(NOT LUX_PORT STREQUAL "desktop")
    add_subdirectory(penumbra/desktop/parser_fuzz)
  endif()
endif()
add_subdirectory(umbra/text)
add_subdirectory(umbra/demux)
add_subdirectory(umbra/manifest)
add_subdirectory(umbra/fetch)
add_subdirectory(umbra/observability)
add_subdirectory(umbra/abr)
add_subdirectory(umbra/ads)
add_subdirectory(umbra/player)
if(LUX_BUILD_UI)
  add_subdirectory(umbra/ui)
  add_subdirectory(umbra/player_ui)
  add_subdirectory(umbra/ads_ui)
endif()
add_subdirectory(umbra/c_api)
if(LUX_APPLE_ARCHIVE_PROBE)
  file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/lux_apple_archive_probe.c"
    CONTENT "int main(void) { return 0; }\n")
  add_executable(lux_apple_archive_probe EXCLUDE_FROM_ALL
    "${CMAKE_BINARY_DIR}/lux_apple_archive_probe.c")
  target_link_libraries(lux_apple_archive_probe PRIVATE umbra::c_api)
  if(TARGET penumbra::apple_port)
    target_link_libraries(lux_apple_archive_probe PRIVATE penumbra::apple_port)
  endif()
  if(NOT LUX_BUILD_TESTS)
    add_subdirectory(test/conformance_driver)
  endif()
  add_executable(lux_apple_conformance_probe EXCLUDE_FROM_ALL
    "${CMAKE_BINARY_DIR}/lux_apple_archive_probe.c")
  target_link_libraries(lux_apple_conformance_probe PRIVATE
    lux_test::conformance_driver)
  if(TARGET penumbra::apple_port)
    target_link_libraries(lux_apple_conformance_probe PRIVATE penumbra::apple_port)
  endif()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
  add_subdirectory(penumbra/web)
  add_subdirectory(web)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  add_subdirectory(antumbra/android/core/src/main/cpp)
  if(LUX_ANDROID_NETWORK_TESTS)
    add_subdirectory(test/penumbra_android/instrumented)
  endif()
endif()
if(LUX_BUILD_ADS OR LUX_BUILD_TESTS)
  add_subdirectory(umbra/ads_player)
endif()
add_subdirectory(antumbra/design_tokens)
if(LUX_PORT STREQUAL "desktop")
  add_library(lux_player INTERFACE)
  add_library(lux::player ALIAS lux_player)
  set_target_properties(lux_player PROPERTIES EXPORT_NAME "lux::player")
  target_link_libraries(lux_player INTERFACE
    umbra::player penumbra::desktop_port)
  install(TARGETS lux_player EXPORT LuxTargets)
endif()
if(LUX_BUILD_UI AND LUX_PORT STREQUAL "desktop")
  add_subdirectory(antumbra/desktop_ui)
endif()
if(LUX_PORT STREQUAL "desktop")
  add_subdirectory(antumbra/apps/lux-cli)
  add_subdirectory(antumbra/apps/lux-theme)
elseif(LUX_FUZZING)
  add_subdirectory(antumbra/apps/lux-cli/scenario_fuzz)
  add_subdirectory(antumbra/apps/lux-theme)
endif()

if(LUX_BUILD_APPLE_XCFRAMEWORK)
  if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "Apple XCFramework assembly requires a macOS host.")
  endif()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_custom_target(lux_apple_xcframework
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_SOURCE_DIR}/tools/apple/build_xcframework.py"
      --source "${CMAKE_SOURCE_DIR}"
      --build-root "${CMAKE_SOURCE_DIR}/build/apple"
      --vcpkg-root "$ENV{VCPKG_ROOT}"
      --slices "${LUX_APPLE_SLICES}"
      --catalyst "$<BOOL:${LUX_APPLE_CATALYST}>"
    USES_TERMINAL
    VERBATIM)
  enable_testing()
  add_test(NAME apple_xcframework_slices
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_SOURCE_DIR}/tools/apple/verify_xcframework.py"
      "${CMAKE_SOURCE_DIR}/build/apple/Lux.xcframework"
      "--slices=${LUX_APPLE_SLICES}")
  add_test(NAME apple_icon_bundles
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_SOURCE_DIR}/tools/apple/icon_bundle.py"
      "${CMAKE_SOURCE_DIR}/build/apple/ui" ${LUX_APPLE_SLICES})
endif()

set(_lux_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Lux")
configure_package_config_file(cmake/LuxConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/LuxConfig.cmake"
  INSTALL_DESTINATION "${_lux_package_dir}")
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/LuxConfigVersion.cmake"
  VERSION "${PROJECT_VERSION}"
  COMPATIBILITY ExactVersion)
install(EXPORT LuxTargets FILE LuxTargets.cmake
  DESTINATION "${_lux_package_dir}")
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/LuxConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/LuxConfigVersion.cmake"
  DESTINATION "${_lux_package_dir}")

if(LUX_WARNINGS_AS_ERRORS AND PROJECT_IS_TOP_LEVEL AND NOT CMAKE_CROSSCOMPILING
    AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_custom_target(lux_range_loop_check ALL
    COMMAND "${Python3_EXECUTABLE}" -B
      "${PROJECT_SOURCE_DIR}/tools/ci/check_range_loops.py"
    COMMENT "Checking range-for loops over string literals"
    VERBATIM)
endif()

if(LUX_BUILD_TESTS)
  if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    add_subdirectory(test/wasm)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Android")
    add_subdirectory(test/android)
  else()
    add_subdirectory(test)
  endif()
endif()
