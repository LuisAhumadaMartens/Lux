add_executable(penumbra_android_port_test
  android_port_test.cc)
target_include_directories(penumbra_android_port_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${PROJECT_SOURCE_DIR}/test")
target_link_libraries(penumbra_android_port_test PRIVATE
  penumbra_android_port penumbra::reference_player umbra::codec
  GTest::gmock GTest::gtest_main Threads::Threads)
lux_target_options(penumbra_android_port_test)
gtest_discover_tests(penumbra_android_port_test
  TEST_PREFIX "penumbra_android_port_test.")
