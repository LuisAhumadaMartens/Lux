add_executable(penumbra_android_port_test
  android_port_playback_test.cc
  android_port_test.cc)
target_compile_definitions(penumbra_android_port_test PRIVATE
  LUX_APPLE_SAMPLE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/test/fixtures/apple_sample"
  LUX_WEB_HLS_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/test/fixtures/web/mse_conformance")
target_include_directories(penumbra_android_port_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${PROJECT_SOURCE_DIR}/test")
target_link_libraries(penumbra_android_port_test PRIVATE
  penumbra_android_port penumbra::reference_player umbra::codec
  lux_test::player_fixture
  GTest::gmock GTest::gtest_main Threads::Threads)
lux_target_options(penumbra_android_port_test)
gtest_discover_tests(penumbra_android_port_test
  TEST_PREFIX "penumbra_android_port_test.")
