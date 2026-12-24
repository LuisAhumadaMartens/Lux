set(test_root "${PROJECT_SOURCE_DIR}/test")
set(support_root "${PROJECT_SOURCE_DIR}/umbra/base/test_support")

add_library(lux_android_network_tests SHARED
  conformance_test.cc
  native_tests.cc
  source_test.cc
  "${test_root}/penumbra_conformance/conformance_fixture.cc"
  "${test_root}/penumbra_conformance/control_runner_adapter.cc"
  "${test_root}/penumbra_conformance/transport_suite.cc"
  "${test_root}/penumbra_desktop/http_test_server.cc"
  "${test_root}/penumbra_interface/fake_network.cc"
  "${test_root}/penumbra_interface/fake_port.cc"
  "${test_root}/penumbra_interface/fake_url_player.cc"
  "${support_root}/fake_tick_clock.cc"
  "${support_root}/test_task_environment.cc"
  "${support_root}/waitable_event.cc")
target_include_directories(lux_android_network_tests PRIVATE
  "${test_root}/penumbra_android"
  "${test_root}/penumbra_conformance/include"
  "${test_root}/penumbra_desktop"
  "${test_root}/penumbra_interface"
  "${support_root}/include")
target_compile_definitions(lux_android_network_tests PRIVATE
  LUX_TEST_SERVER_WITHOUT_TLS)
target_link_libraries(lux_android_network_tests PRIVATE
  penumbra_android_http penumbra::interface umbra::base umbra::observability
  umbra::source absl::status absl::statusor absl::strings absl::time
  GTest::gtest log)
target_link_options(lux_android_network_tests PRIVATE
  -Wl,-z,max-page-size=16384
  -Wl,--no-undefined)
lux_target_options(lux_android_network_tests)
