set(_settings_index "${PROJECT_SOURCE_DIR}/docs/reference/settings/index.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_settings_index}")
file(READ "${_settings_index}" LUX_CLI_SETTINGS_DATA)
if(LUX_CLI_SETTINGS_DATA MATCHES "\\)luxsettings\"")
  message(FATAL_ERROR "Settings index contains the C++ raw string delimiter")
endif()
configure_file(settings_index.h.in settings_index.h @ONLY)

add_library(lux_cli_scenario STATIC scenario.cc)
target_include_directories(lux_cli_scenario PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(lux_cli_scenario PRIVATE absl::strings)
lux_target_options(lux_cli_scenario)

function(lux_cli_executable name player_source)
  add_executable(${name} main.cc args.cc ${player_source})
  target_include_directories(${name} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}")
  target_link_libraries(${name} PRIVATE lux::player lux_cli_scenario)
  if(LUX_BUILD_UI)
    target_link_libraries(${name} PRIVATE lux::desktop_ui)
    target_compile_definitions(${name} PRIVATE LUX_CLI_DESKTOP_UI=1)
  endif()
  lux_target_options(${name})
endfunction()

lux_cli_executable(lux-cli plain_player.cc)
if(LUX_BUILD_TESTS AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$")
  lux_cli_executable(lux-cli-capture capture_player.cc)
  target_include_directories(lux-cli-capture PRIVATE "${PROJECT_SOURCE_DIR}")
  target_link_libraries(lux-cli-capture PRIVATE
    penumbra::desktop penumbra::desktop_port penumbra::file_stream
    umbra::observability umbra::pipeline absl::time)
endif()
