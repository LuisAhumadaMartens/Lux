add_executable(umbra_theme_unittests
  bundle_test.cc
  folder_test.cc
  limits_test.cc
  svg_icon_test.cc)
target_compile_definitions(umbra_theme_unittests PRIVATE
  LUX_ICON_CATALOGUE="${PROJECT_SOURCE_DIR}/design/icons/icons.json"
  LUX_ICON_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/golden/icons.txt")
target_link_libraries(umbra_theme_unittests PRIVATE
  umbra::theme GTest::gtest_main)
lux_target_options(umbra_theme_unittests)
lux_disable_exceptions(umbra_theme_unittests)
gtest_discover_tests(umbra_theme_unittests
  TEST_PREFIX "umbra_theme_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)
