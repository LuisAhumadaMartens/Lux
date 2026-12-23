add_library(lux_theme_tool STATIC theme_tool.cc lottie_import.cc)
target_include_directories(lux_theme_tool PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(lux_theme_tool
  PUBLIC
    penumbra::interface
  PRIVATE
    umbra::theme
    absl::status
    absl::statusor
    absl::strings)
lux_target_options(lux_theme_tool)
lux_disable_exceptions(lux_theme_tool)

if(LUX_PORT STREQUAL "desktop")
  add_executable(lux-theme main.cc)
  target_link_libraries(lux-theme PRIVATE
    lux_theme_tool penumbra::desktop_crypto)
  lux_target_options(lux-theme)
  lux_disable_exceptions(lux-theme)
endif()
