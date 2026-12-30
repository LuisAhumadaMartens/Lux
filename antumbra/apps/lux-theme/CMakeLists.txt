find_package(PkgConfig REQUIRED)
pkg_check_modules(WOFF2ENC REQUIRED IMPORTED_TARGET GLOBAL libwoff2enc)
find_package(harfbuzz CONFIG REQUIRED GLOBAL)

add_library(lux_theme_tool STATIC
  font_subsetter.cc
  lottie_import.cc
  signature_check.cc
  theme_tool.cc
  woff2_encoder.cc)
target_include_directories(lux_theme_tool PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(lux_theme_tool
  PUBLIC
    penumbra::interface
  PRIVATE
    umbra::theme
    umbra::theme_font_sanitiser
    PkgConfig::WOFF2ENC
    harfbuzz::harfbuzz-subset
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
