add_library(umbra_api_conformance STATIC
  element_harness.cc
  event_trace.cc)
add_library(lux_test::api_conformance ALIAS umbra_api_conformance)
target_include_directories(umbra_api_conformance PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(umbra_api_conformance PUBLIC
  lux_test::player_fixture
  absl::strings
  absl::str_format
  absl::time)
lux_target_options(umbra_api_conformance)
lux_disable_exceptions(umbra_api_conformance)

add_library(umbra_api_conformance_drm STATIC
  drm_session_harness.cc)
add_library(lux_test::api_conformance_drm ALIAS umbra_api_conformance_drm)
target_include_directories(umbra_api_conformance_drm PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(umbra_api_conformance_drm PUBLIC
  umbra::drm_license
  absl::strings)
lux_target_options(umbra_api_conformance_drm)
lux_disable_exceptions(umbra_api_conformance_drm)

add_library(umbra_api_conformance_ad_timeline STATIC
  ad_timeline_fixture.cc)
add_library(lux_test::api_conformance_ad_timeline ALIAS
  umbra_api_conformance_ad_timeline)
target_include_directories(umbra_api_conformance_ad_timeline PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(umbra_api_conformance_ad_timeline PUBLIC
  "LUX_AD_TIMELINE_DIRECTORY=\"${CMAKE_CURRENT_SOURCE_DIR}/ad_timelines\"")
target_link_libraries(umbra_api_conformance_ad_timeline PUBLIC
  absl::strings)
lux_target_options(umbra_api_conformance_ad_timeline)
lux_disable_exceptions(umbra_api_conformance_ad_timeline)

add_executable(umbra_api_conformance_tests
  ad_model_conformance_test.cc
  ad_timeline_conformance_test.cc
  drm_trace_test.cc
  event_trace_test.cc
  live_timeline_conformance_test.cc
  wpt_media_elements_test.cc)
target_compile_definitions(umbra_api_conformance_tests PRIVATE
  "LUX_TRACE_DIRECTORY=\"${CMAKE_CURRENT_SOURCE_DIR}/traces\""
  "LUX_DRM_TRACE_DIRECTORY=\"${CMAKE_CURRENT_SOURCE_DIR}/drm_traces\""
  "LUX_LIVE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/umbra/demux/fixtures\"")
target_link_libraries(umbra_api_conformance_tests PRIVATE
  lux_test::api_conformance lux_test::api_conformance_drm
  lux_test::api_conformance_ad_timeline umbra::manifest GTest::gtest_main)
if(LUX_PORT STREQUAL "desktop")
  target_compile_definitions(umbra_api_conformance_tests PRIVATE
    LUX_API_CONFORMANCE_DEFAULT_PORT=1)
elseif(LUX_PORT STREQUAL "apple")
  target_compile_definitions(umbra_api_conformance_tests PRIVATE
    LUX_API_CONFORMANCE_APPLE_PORT=1)
  target_link_libraries(umbra_api_conformance_tests PRIVATE
    penumbra::apple_port)
endif()
lux_target_options(umbra_api_conformance_tests)
lux_disable_exceptions(umbra_api_conformance_tests)
gtest_discover_tests(umbra_api_conformance_tests
  TEST_PREFIX "umbra_api_conformance_tests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300 LABELS "api_conformance;fake_port")

if(LUX_PORT STREQUAL "desktop")
  add_executable(desktop_api_conformance_tests desktop_media_elements_test.cc)
  target_include_directories(desktop_api_conformance_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/antumbra/apps/lux-cli")
  target_compile_definitions(desktop_api_conformance_tests PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\"")
  target_link_libraries(desktop_api_conformance_tests PRIVATE
    lux_test::api_conformance penumbra::desktop_port umbra::source
    GTest::gmock_main)
  lux_target_options(desktop_api_conformance_tests)
  lux_disable_exceptions(desktop_api_conformance_tests)
  gtest_discover_tests(desktop_api_conformance_tests
    TEST_PREFIX "desktop_api_conformance_tests."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 90 LABELS "api_conformance;conformance")
endif()
