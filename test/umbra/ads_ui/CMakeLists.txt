add_executable(umbra_ads_ui_unittests ad_ui_bridge_test.cc)
target_link_libraries(umbra_ads_ui_unittests PRIVATE
  umbra::ads_ui umbra::ads umbra::ui_test_support GTest::gtest_main)
lux_target_options(umbra_ads_ui_unittests)
lux_disable_exceptions(umbra_ads_ui_unittests)
gtest_discover_tests(umbra_ads_ui_unittests
  TEST_PREFIX "umbra_ads_ui_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)
