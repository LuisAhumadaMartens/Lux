add_executable(penumbra_android_test
  android_http_transport_test.cc callback_registry_test.cc fake_http_stack.cc)
target_link_libraries(penumbra_android_test PRIVATE
  penumbra_android_http GTest::gtest_main)
lux_target_options(penumbra_android_test)
gtest_discover_tests(penumbra_android_test
  TEST_PREFIX "penumbra_android_test.")

add_executable(penumbra_android_conformance_test
  transport_conformance_test.cc fake_http_stack.cc
  ../penumbra_conformance/conformance_fixture.cc
  ../penumbra_conformance/transport_suite.cc)
target_link_libraries(penumbra_android_conformance_test PRIVATE
  penumbra_android_http lux_test::fake_port penumbra::conformance_support
  umbra::base_test_support umbra::observability umbra::source
  GTest::gtest_main)
lux_target_options(penumbra_android_conformance_test)
gtest_discover_tests(penumbra_android_conformance_test
  TEST_PREFIX "penumbra_conformance.android.")
