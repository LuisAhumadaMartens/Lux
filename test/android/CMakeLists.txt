set(_base_tests "${PROJECT_SOURCE_DIR}/test/umbra/base")
add_executable(lux_android_base_tests
  "${PROJECT_SOURCE_DIR}/test/umbra_base_smoke_test.cc"
  "${_base_tests}/bit_reader_test.cc"
  "${_base_tests}/byte_reader_test.cc"
  "${_base_tests}/der_reader_test.cc"
  "${_base_tests}/executor_harness.cc"
  "${_base_tests}/json_test.cc"
  "${_base_tests}/sequence_checker_test.cc"
  "${_base_tests}/status_test.cc"
  "${_base_tests}/task_runner_test.cc"
  "${_base_tests}/test_task_environment_test.cc"
  "${_base_tests}/thread_pool_test.cc"
  "${_base_tests}/url_redactor_test.cc"
  "${_base_tests}/weak_ptr_test.cc")
target_link_libraries(lux_android_base_tests PRIVATE
  umbra::base_test_support GTest::gtest_main)
lux_target_options(lux_android_base_tests)
lux_disable_exceptions(lux_android_base_tests)

set(_settings_tests "${PROJECT_SOURCE_DIR}/test/umbra/settings")
add_library(lux_android_settings_all_types STATIC
  "${_settings_tests}/all_types/all_types_registry.cc")
target_include_directories(lux_android_settings_all_types PUBLIC
  "${_settings_tests}/all_types/include")
target_link_libraries(lux_android_settings_all_types PUBLIC umbra::settings)
lux_target_options(lux_android_settings_all_types)
lux_disable_exceptions(lux_android_settings_all_types)

add_executable(lux_android_settings_tests
  "${_settings_tests}/all_types_test.cc"
  "${_settings_tests}/concurrency_test.cc"
  "${_settings_tests}/parser_test.cc"
  "${_settings_tests}/registry_test.cc"
  "${_settings_tests}/store_test.cc")
target_link_libraries(lux_android_settings_tests PRIVATE
  umbra::settings lux_android_settings_all_types umbra::base_test_support
  GTest::gtest_main Threads::Threads)
lux_target_options(lux_android_settings_tests)
lux_disable_exceptions(lux_android_settings_tests)

add_executable(lux_android_canary_tests
  "${CMAKE_CURRENT_SOURCE_DIR}/canary_test.cc")
target_link_libraries(lux_android_canary_tests PRIVATE GTest::gtest_main)
lux_target_options(lux_android_canary_tests)
lux_disable_exceptions(lux_android_canary_tests)

add_custom_target(lux_android_native_tests
  DEPENDS lux_android_base_tests lux_android_settings_tests
    lux_android_canary_tests)
