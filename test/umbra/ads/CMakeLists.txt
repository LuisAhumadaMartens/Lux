add_executable(umbra_ads_unittests
  ad_manager_test.cc beacon_dispatcher_test.cc provider_test.cc
  obstruction_registry_test.cc media_file_selector_test.cc vast_parser_test.cc
  vast_macros_test.cc vmap_parser_test.cc vast_tracking_test.cc
  interstitial_schedule_test.cc interstitial_asset_list_test.cc
  interstitial_session_test.cc dash_sgai_session_test.cc
  ad_timeline_test.cc ad_clock_test.cc ad_model_selection_test.cc
  timed_metadata_router_test.cc
  click_through_test.cc)
target_link_libraries(umbra_ads_unittests PRIVATE
  umbra::ads umbra::ad_timeline umbra::manifest umbra::settings
  GTest::gtest_main)
target_link_libraries(umbra_ads_unittests PRIVATE umbra::base_test_support)
target_include_directories(umbra_ads_unittests PRIVATE
  "${PROJECT_SOURCE_DIR}/umbra/ads/internal_include"
  "${PROJECT_SOURCE_DIR}/penumbra/interface/internal_include"
  "${PROJECT_SOURCE_DIR}/umbra/settings/internal_include")
target_compile_definitions(umbra_ads_unittests PRIVATE
  LUX_ADS_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/test/umbra/manifest/fixtures"
  LUX_VAST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
lux_target_options(umbra_ads_unittests)
lux_disable_exceptions(umbra_ads_unittests)
gtest_discover_tests(umbra_ads_unittests
  TEST_PREFIX "umbra_ads_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)

if(NOT CMAKE_CROSSCOMPILING)
  add_executable(umbra_ads_vast_model_dump vast_model_dump.cc)
  target_link_libraries(umbra_ads_vast_model_dump PRIVATE umbra::ads umbra::base)
  target_include_directories(umbra_ads_vast_model_dump PRIVATE
    "${PROJECT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/umbra/ads/internal_include"
    "${PROJECT_SOURCE_DIR}/umbra/base/internal_include")
  lux_target_options(umbra_ads_vast_model_dump)
endif()

if(LUX_PORT STREQUAL "desktop")
  find_package(CURL CONFIG REQUIRED)
  find_package(OpenSSL REQUIRED)
  add_executable(umbra_ads_beacon_http_test
    beacon_http_test.cc
    "${PROJECT_SOURCE_DIR}/test/penumbra_desktop/http_test_server.cc")
  target_link_libraries(umbra_ads_beacon_http_test PRIVATE
    umbra::ads umbra::base_test_support penumbra::desktop_http CURL::libcurl
    OpenSSL::SSL OpenSSL::Crypto Threads::Threads GTest::gtest_main)
  target_include_directories(umbra_ads_beacon_http_test PRIVATE
    "${PROJECT_SOURCE_DIR}/umbra/ads/internal_include"
    "${PROJECT_SOURCE_DIR}/penumbra/desktop/internal_include"
    "${PROJECT_SOURCE_DIR}/test/penumbra_desktop")
  lux_target_options(umbra_ads_beacon_http_test)
  gtest_discover_tests(umbra_ads_beacon_http_test
    TEST_PREFIX "umbra_ads_beacon_http_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)
endif()
