add_library(lux_conformance_driver STATIC driver.cc)
add_library(lux_test::conformance_driver ALIAS lux_conformance_driver)
target_include_directories(lux_conformance_driver PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(lux_conformance_driver PRIVATE
  "${PROJECT_SOURCE_DIR}/umbra/c_api/internal_include"
  "${PROJECT_SOURCE_DIR}/umbra/player/internal_include"
  "${PROJECT_SOURCE_DIR}/umbra/pipeline/internal_include"
  "${PROJECT_SOURCE_DIR}/umbra/settings/internal_include")
target_link_libraries(lux_conformance_driver PRIVATE
  umbra::c_api umbra::player umbra::pipeline umbra::settings
  penumbra::interface absl::status absl::time)
if(LUX_BUILD_TESTS)
  target_link_libraries(lux_conformance_driver PRIVATE
    lux_test::fake_port lux_test::fake_sample_source lux_test::fixture_source)
else()
  target_sources(lux_conformance_driver PRIVATE
    "${PROJECT_SOURCE_DIR}/test/penumbra_conformance/control_runner_adapter.cc"
    "${PROJECT_SOURCE_DIR}/test/penumbra_interface/fake_network.cc"
    "${PROJECT_SOURCE_DIR}/test/penumbra_interface/fake_port.cc"
    "${PROJECT_SOURCE_DIR}/test/penumbra_interface/fake_url_player.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/pipeline/fake_sample_source.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/player/fixture_source.cc")
  target_include_directories(lux_conformance_driver PRIVATE
    "${PROJECT_SOURCE_DIR}/test/penumbra_conformance/include"
    "${PROJECT_SOURCE_DIR}/test/penumbra_interface"
    "${PROJECT_SOURCE_DIR}/test/umbra/pipeline"
    "${PROJECT_SOURCE_DIR}/test/umbra/player")
endif()
lux_target_options(lux_conformance_driver)

if(LUX_BUILD_TESTS AND NOT EMSCRIPTEN)
  add_executable(lux_conformance_driver_test driver_test.cc)
  target_compile_definitions(lux_conformance_driver_test PRIVATE
    "LUX_TRACE_DIRECTORY=\"${PROJECT_SOURCE_DIR}/test/api_conformance/traces\"")
  target_link_libraries(lux_conformance_driver_test PRIVATE
    lux_test::conformance_driver lux_test::api_conformance umbra::c_api
    absl::strings GTest::gtest_main)
  lux_target_options(lux_conformance_driver_test)
  gtest_discover_tests(lux_conformance_driver_test
    TEST_PREFIX "lux_conformance_driver_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300 LABELS "api_conformance;fake_port")
endif()
