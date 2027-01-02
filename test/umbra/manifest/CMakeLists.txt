add_executable(umbra_manifest_unittests
  dash_live_test.cc
  ../source/fake_http_transport.cc
  ids_test.cc
  dash_mpd_parser_test.cc
  dash_published_mpd_test.cc
  dash_scte35_fixture_test.cc
  dash_sgai_test.cc
  hls_delivery_test.cc
  hls_live_test.cc
  hls_low_latency_test.cc
  hls_published_master_test.cc
  hls_refresh_test.cc
  hls_parser_test.cc
  presentation_test.cc
  protection_golden_test.cc
  protection_test.cc
  scte35_test.cc
  segment_index_test.cc)
target_link_libraries(umbra_manifest_unittests PRIVATE
  umbra::manifest umbra::demux umbra::base_test_support GTest::gtest_main)
target_include_directories(umbra_manifest_unittests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${PROJECT_SOURCE_DIR}/test/umbra/source")
target_compile_definitions(umbra_manifest_unittests PRIVATE
  LUX_MANIFEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
lux_target_options(umbra_manifest_unittests)
lux_disable_exceptions(umbra_manifest_unittests)
gtest_discover_tests(umbra_manifest_unittests
  TEST_PREFIX "umbra_manifest_unittests."
  DISCOVERY_TIMEOUT 60)

if(EMSCRIPTEN)
  return()
endif()

add_executable(hls_parser_benchmark hls_parser_benchmark.cc)
target_link_libraries(hls_parser_benchmark PRIVATE
  umbra::manifest benchmark::benchmark_main)
lux_target_options(hls_parser_benchmark)
add_test(NAME hls_parser_benchmark
  COMMAND hls_parser_benchmark --benchmark_min_time=0.01s)
set_tests_properties(hls_parser_benchmark PROPERTIES LABELS benchmark)

add_executable(dash_mpd_parser_benchmark dash_mpd_parser_benchmark.cc)
target_link_libraries(dash_mpd_parser_benchmark PRIVATE
  umbra::manifest benchmark::benchmark_main)
lux_target_options(dash_mpd_parser_benchmark)
add_test(NAME dash_mpd_parser_benchmark
  COMMAND dash_mpd_parser_benchmark --benchmark_min_time=0.01s)
set_tests_properties(dash_mpd_parser_benchmark PROPERTIES LABELS benchmark)
