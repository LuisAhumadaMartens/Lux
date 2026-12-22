add_executable(umbra_theme_unittests
  bundle_test.cc
  folder_test.cc
  limits_test.cc)
target_link_libraries(umbra_theme_unittests PRIVATE
  umbra::theme GTest::gtest_main)
lux_target_options(umbra_theme_unittests)
lux_disable_exceptions(umbra_theme_unittests)
gtest_discover_tests(umbra_theme_unittests
  TEST_PREFIX "umbra_theme_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)
