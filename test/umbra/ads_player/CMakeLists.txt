add_executable(umbra_ads_player_unittests ad_break_report_test.cc
  timed_metadata_feed_test.cc)
target_link_libraries(umbra_ads_player_unittests PRIVATE
  umbra::ads_player lux_test::player_fixture GTest::gtest_main)
lux_target_options(umbra_ads_player_unittests)
lux_disable_exceptions(umbra_ads_player_unittests)
gtest_discover_tests(umbra_ads_player_unittests
  TEST_PREFIX "umbra_ads_player_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)
