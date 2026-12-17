add_library(lux_cli_scenario STATIC ../scenario.cc)
target_include_directories(lux_cli_scenario PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(lux_cli_scenario PRIVATE absl::strings)
lux_target_options(lux_cli_scenario)
