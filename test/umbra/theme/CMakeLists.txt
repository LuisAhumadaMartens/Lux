add_executable(umbra_theme_unittests
  animation_test.cc
  bundle_test.cc
  colour_test.cc
  corpus_test.cc
  default_icons_test.cc
  folder_test.cc
  layout_test.cc
  font_order_test.cc
  font_sfnt_test.cc
  font_spdx_test.cc
  limits_test.cc
  manifest_fonts_test.cc
  manifest_test.cc
  official_themes_test.cc
  projection_test.cc
  raster_test.cc
  resolver_test.cc
  svg_icon_test.cc
  svg_writer_test.cc
  theme_fonts_test.cc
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
  add_executable(umbra_theme_font_sanitiser_tests font_sanitiser_test.cc)
  target_compile_definitions(umbra_theme_font_sanitiser_tests PRIVATE
    LUX_TEST_FONT_DIR="${PROJECT_SOURCE_DIR}/test/antumbra/desktop_ui/captions")
  target_link_libraries(umbra_theme_font_sanitiser_tests PRIVATE
    umbra::theme_font_sanitiser GTest::gtest_main)
  lux_target_options(umbra_theme_font_sanitiser_tests)
  lux_disable_exceptions(umbra_theme_font_sanitiser_tests)
  gtest_discover_tests(umbra_theme_font_sanitiser_tests
    TEST_PREFIX "umbra_theme_font_sanitiser_tests."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)
endif()
