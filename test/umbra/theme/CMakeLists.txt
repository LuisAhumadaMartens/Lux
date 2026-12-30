add_executable(umbra_theme_unittests
  animation_test.cc
  bundle_test.cc
  colour_test.cc
  compiled_test.cc
  corpus_test.cc
  default_icons_test.cc
  folder_test.cc
  layout_test.cc
  font_order_test.cc
  font_sfnt_test.cc
  font_spdx_test.cc
  library_test.cc
  limits_test.cc
  manifest_fonts_test.cc
  manifest_test.cc
  official_themes_test.cc
  projection_test.cc
  raster_test.cc
  registry_test.cc
  resolver_test.cc
  section_decode_test.cc
  semantic_version_test.cc
  sigstore_bundle_test.cc
  store_test.cc
  svg_icon_test.cc
  svg_writer_test.cc
  theme_fonts_test.cc
  trust_snapshot_test.cc
  video_filter_test.cc)
target_compile_definitions(umbra_theme_unittests PRIVATE
  LUX_ICON_CATALOGUE="${PROJECT_SOURCE_DIR}/design/icons/icons.json"
  LUX_ICON_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/golden/icons.txt"
  LUX_OFFICIAL_THEMES="${PROJECT_SOURCE_DIR}/themes"
  LUX_THEME_CORPUS="${PROJECT_SOURCE_DIR}/design/contract/corpus"
  LUX_COLOUR_VECTORS="${PROJECT_SOURCE_DIR}/tools/design/fixtures/colour-vectors.json"
  LUX_FILTER_VECTORS="${PROJECT_SOURCE_DIR}/test/fixtures/video_filter_vectors.json"
  LUX_THEME_FIXTURES="${PROJECT_SOURCE_DIR}/tools/design/fixtures"
  LUX_THEME_CONTRACT_FILE="${PROJECT_SOURCE_DIR}/design/contract/contract.json"
  LUX_THEME_SCHEMA="${PROJECT_SOURCE_DIR}/design/contract/theme.schema.json"
  LUX_THEME_CASES="${PROJECT_SOURCE_DIR}/tools/design/theme_contract_cases.json")
target_link_libraries(umbra_theme_unittests PRIVATE
  umbra::theme GTest::gtest_main)
lux_target_options(umbra_theme_unittests)
lux_disable_exceptions(umbra_theme_unittests)
gtest_discover_tests(umbra_theme_unittests
  TEST_PREFIX "umbra_theme_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)

if(TARGET umbra::theme_font_sanitiser)
  target_link_libraries(umbra_theme_unittests PRIVATE umbra::theme_font_sanitiser)
  add_executable(umbra_theme_font_sanitiser_tests font_sanitiser_test.cc)
  target_compile_definitions(umbra_theme_font_sanitiser_tests PRIVATE
    LUX_TEST_FONT_DIR="${PROJECT_SOURCE_DIR}/test/antumbra/desktop_ui/captions")
  target_link_libraries(umbra_theme_font_sanitiser_tests PRIVATE
    umbra::theme umbra::theme_font_sanitiser GTest::gtest_main)
  lux_target_options(umbra_theme_font_sanitiser_tests)
  lux_disable_exceptions(umbra_theme_font_sanitiser_tests)
  gtest_discover_tests(umbra_theme_font_sanitiser_tests
    TEST_PREFIX "umbra_theme_font_sanitiser_tests."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)
else()
  target_sources(umbra_theme_unittests PRIVATE
    "${PROJECT_SOURCE_DIR}/umbra/theme/font_sfnt.cc")
endif()

if(EMSCRIPTEN)
  return()
endif()

if(TARGET penumbra::desktop_crypto)
  find_package(OpenSSL 3.5 REQUIRED COMPONENTS Crypto)
  add_library(umbra_theme_test_sigstore STATIC
    signature/sigstore_test_authority.cc)
  target_include_directories(umbra_theme_test_sigstore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/signature")
  target_link_libraries(umbra_theme_test_sigstore PRIVATE
    OpenSSL::Crypto absl::strings)
  lux_target_options(umbra_theme_test_sigstore)
  lux_disable_exceptions(umbra_theme_test_sigstore)
  add_executable(umbra_theme_signature_tests
    signature/registry_signature_test.cc
    signature/signature_verifier_test.cc)
  target_include_directories(umbra_theme_signature_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(umbra_theme_signature_tests PRIVATE
    LUX_OFFICIAL_THEMES="${PROJECT_SOURCE_DIR}/themes")
  target_link_libraries(umbra_theme_signature_tests PRIVATE
    umbra_theme_test_sigstore umbra::theme penumbra::desktop_crypto
    GTest::gtest_main)
  lux_target_options(umbra_theme_signature_tests)
  lux_disable_exceptions(umbra_theme_signature_tests)
  gtest_discover_tests(umbra_theme_signature_tests
    TEST_PREFIX "umbra_theme_signature_tests."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)
endif()

if(LUX_BUILD_UI)
  add_executable(embedded_theme_benchmark embedded_theme_benchmark.cc)
  target_link_libraries(embedded_theme_benchmark PRIVATE
    umbra::embedded_themes umbra::theme_runtime umbra::theme_icons
    benchmark::benchmark_main)
  lux_target_options(embedded_theme_benchmark)
  add_test(NAME embedded_theme_benchmark
    COMMAND embedded_theme_benchmark --benchmark_min_time=0.01s)
  set_tests_properties(embedded_theme_benchmark PROPERTIES
    LABELS benchmark FAIL_REGULAR_EXPRESSION "ERROR OCCURRED")
endif()

set(_themes_script "${PROJECT_SOURCE_DIR}/test/build/themes/select_themes.cmake")
foreach(_case default given empty_without_renderer)
  add_test(NAME "lux_themes_selection.${_case}"
    COMMAND "${CMAKE_COMMAND}" "-DPROJECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
      "-DCASE=${_case}" -P "${_themes_script}")
endforeach()
add_test(NAME lux_themes_selection.empty_with_renderer
  COMMAND "${CMAKE_COMMAND}" "-DPROJECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    -DCASE=empty -P "${_themes_script}")
set_tests_properties(lux_themes_selection.empty_with_renderer PROPERTIES
  PASS_REGULAR_EXPRESSION "LUX_THEMES is empty")
set_tests_properties(
  lux_themes_selection.default lux_themes_selection.given
  lux_themes_selection.empty_without_renderer
  lux_themes_selection.empty_with_renderer
  PROPERTIES LABELS unit)

if(LUX_THEME_TOOL OR (LUX_PORT STREQUAL "desktop"
    AND NOT CMAKE_CROSSCOMPILING))
  set(_second "${CMAKE_CURRENT_BINARY_DIR}/second_theme/second")
  file(REMOVE_RECURSE "${_second}")
  file(COPY "${PROJECT_SOURCE_DIR}/themes/classic/" DESTINATION "${_second}")
  file(GLOB_RECURSE _classic_files "${PROJECT_SOURCE_DIR}/themes/classic/*")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${_classic_files})
  file(READ "${_second}/theme.json" _second_manifest)
  string(REPLACE "cat.lux.theme.classic" "cat.lux.theme.second"
    _second_manifest "${_second_manifest}")
  file(WRITE "${_second}/theme.json" "${_second_manifest}")
  lux_embed_themes(umbra_theme_test_embedded
    FOLDERS themes/classic "${_second}")
  add_executable(umbra_embedded_themes_unittests embedded_themes_test.cc)
  target_compile_definitions(umbra_embedded_themes_unittests PRIVATE
    LUX_OFFICIAL_THEMES="${PROJECT_SOURCE_DIR}/themes")
  target_link_libraries(umbra_embedded_themes_unittests PRIVATE
    umbra_theme_test_embedded umbra::theme GTest::gtest_main)
  lux_target_options(umbra_embedded_themes_unittests)
  lux_disable_exceptions(umbra_embedded_themes_unittests)
  gtest_discover_tests(umbra_embedded_themes_unittests
    TEST_PREFIX "umbra_embedded_themes_unittests."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)
endif()
