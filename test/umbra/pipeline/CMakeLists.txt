add_library(umbra_pipeline_test_support STATIC fake_sample_source.cc)
add_library(lux_test::fake_sample_source ALIAS umbra_pipeline_test_support)
target_include_directories(umbra_pipeline_test_support PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(umbra_pipeline_test_support PUBLIC umbra::pipeline)
lux_target_options(umbra_pipeline_test_support)
lux_disable_exceptions(umbra_pipeline_test_support)

add_executable(umbra_pipeline_unittests
  adaptation_limits_test.cc
  video_variants_test.cc
  buffer_manager_test.cc
  dash_index_resolver_test.cc
  elementary_stream_source_test.cc
  delivery_accounting_test.cc
  hls_index_resolver_test.cc
  interstitial_splicer_test.cc
  live_latency_controller_test.cc
  producer_clock_test.cc
  live_timeline_test.cc
  adaptive_source_link_test.cc
  adaptive_source_test.cc
  memory_profile_test.cc
  event_queue_test.cc
  output_conditions_tracker_test.cc
  playback_path_test.cc
  playback_state_machine_test.cc
  playback_state_machine_url_test.cc
  playback_state_test.cc
  progressive_source_test.cc
  sample_ledger_test.cc
  sample_store_splice_test.cc
  sample_store_test.cc
  stream_output_mode_test.cc
  track_switch_test.cc
  url_player_emulation_test.cc
  "${PROJECT_SOURCE_DIR}/test/umbra/demux/flv_builder.cc"
  "${PROJECT_SOURCE_DIR}/test/umbra/demux/mkv_builder.cc"
  "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
  "${PROJECT_SOURCE_DIR}/test/umbra/demux/ts_builder.cc"
  "${PROJECT_SOURCE_DIR}/test/umbra/source/fake_data_source.cc")
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Emscripten|Android|iOS|tvOS)$")
  target_sources(umbra_pipeline_unittests PRIVATE fallback_source_test.cc)
endif()
target_include_directories(umbra_pipeline_unittests PRIVATE
  "${PROJECT_SOURCE_DIR}/test/umbra/demux"
  "${PROJECT_SOURCE_DIR}/test/umbra/source")
target_link_libraries(umbra_pipeline_unittests PRIVATE
  umbra::pipeline umbra::manifest lux_test::fake_sample_source lux_test::fake_port
  penumbra::reference_player GTest::gtest_main)
if(TARGET penumbra::apple_capability)
  target_link_libraries(umbra_pipeline_unittests PRIVATE
    penumbra::apple_capability)
  target_compile_definitions(umbra_pipeline_unittests PRIVATE
    LUX_TEST_APPLE_CAPABILITIES)
endif()
lux_target_options(umbra_pipeline_unittests)
lux_disable_exceptions(umbra_pipeline_unittests)
target_compile_definitions(umbra_pipeline_unittests PRIVATE
  LUX_ADAPTIVE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/test/umbra/demux/fixtures"
  LUX_PROGRESSIVE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/test/umbra/demux/fixtures")
gtest_discover_tests(umbra_pipeline_unittests
  TEST_PREFIX "umbra_pipeline_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)
