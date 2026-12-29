add_library(umbra_settings_all_types STATIC
  all_types/all_types_registry.cc)
target_include_directories(umbra_settings_all_types PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/all_types/include")
target_link_libraries(umbra_settings_all_types PUBLIC umbra::settings)
lux_target_options(umbra_settings_all_types)
lux_disable_exceptions(umbra_settings_all_types)

add_executable(umbra_settings_unittests
  all_types_test.cc
  concurrency_test.cc
  parser_test.cc
  registry_test.cc
  store_test.cc)
target_link_libraries(umbra_settings_unittests PRIVATE
  umbra::settings umbra_settings_all_types umbra::base_test_support
  GTest::gtest_main Threads::Threads)
lux_target_options(umbra_settings_unittests)
lux_disable_exceptions(umbra_settings_unittests)
gtest_discover_tests(umbra_settings_unittests
  TEST_PREFIX "umbra_settings_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)

if(EMSCRIPTEN)
  return()
endif()

add_executable(settings_lookup_benchmark settings_lookup_benchmark.cc)
target_link_libraries(settings_lookup_benchmark PRIVATE
  umbra::settings benchmark::benchmark_main)
lux_target_options(settings_lookup_benchmark)
add_test(NAME settings_lookup_benchmark
  COMMAND settings_lookup_benchmark --benchmark_min_time=0.01s)
set_tests_properties(settings_lookup_benchmark PROPERTIES LABELS benchmark)
