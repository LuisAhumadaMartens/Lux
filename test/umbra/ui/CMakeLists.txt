add_library(umbra_ui_test_support STATIC harness.cc golden_json.cc)
add_library(umbra::ui_test_support ALIAS umbra_ui_test_support)
set_target_properties(umbra_ui_test_support PROPERTIES
  EXPORT_NAME "umbra::ui_test_support")
target_include_directories(umbra_ui_test_support PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(umbra_ui_test_support PUBLIC
  umbra::ui umbra::base_test_support)
lux_target_options(umbra_ui_test_support)
lux_disable_exceptions(umbra_ui_test_support)

add_executable(umbra_ui_unittests
  animation_test.cc
  behavior_test.cc
  driver_test.cc
  error_details_test.cc
  fuzz_test.cc
  golden_test.cc
  layout_test.cc
  player_menu_test.cc
  progress_test.cc
  sizing_test.cc
  skip_feedback_test.cc
  statistics_test.cc
  up_next_test.cc
  view_model_json_test.cc)
target_link_libraries(umbra_ui_unittests PRIVATE
  umbra::ui_test_support umbra::theme GTest::gtest_main)
target_compile_definitions(umbra_ui_unittests PRIVATE
  LUX_UI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
  LUX_THEME_FIXTURES="${PROJECT_SOURCE_DIR}/tools/design/fixtures"
  LUX_OFFICIAL_THEMES="${PROJECT_SOURCE_DIR}/themes"
  LUX_UI_STRINGS="${PROJECT_SOURCE_DIR}/ui/strings.json")
lux_target_options(umbra_ui_unittests)
lux_disable_exceptions(umbra_ui_unittests)
gtest_discover_tests(umbra_ui_unittests
  TEST_PREFIX "umbra_ui_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)

if(EMSCRIPTEN)
  return()
endif()

add_executable(ui_benchmark ui_benchmark.cc)
target_link_libraries(ui_benchmark PRIVATE
  umbra::ui_test_support benchmark::benchmark_main)
lux_target_options(ui_benchmark)
add_test(NAME ui_benchmark
  COMMAND ui_benchmark --benchmark_min_time=0.01s)
set_tests_properties(ui_benchmark PROPERTIES LABELS benchmark)
