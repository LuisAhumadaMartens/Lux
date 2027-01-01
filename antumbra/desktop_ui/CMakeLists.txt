find_package(SDL3 3.4 CONFIG REQUIRED)
find_package(Freetype REQUIRED)
find_package(harfbuzz CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WOFF2DEC REQUIRED IMPORTED_TARGET GLOBAL libwoff2dec)
include("${PROJECT_SOURCE_DIR}/cmake/LuxEmbedBlob.cmake")

set(_font_source "${CMAKE_CURRENT_BINARY_DIR}/embedded_font.cc")
lux_embed_blob("${_font_source}" "lux/desktop_ui/embedded_font.h"
  "lux::desktop_ui" EmbeddedFontData
  "${CMAKE_CURRENT_SOURCE_DIR}/fonts/Inter-Regular.ttf")

add_library(antumbra_desktop_ui STATIC
  accessibility_publisher.cc
  accessibility_tree.cc
  accessibility_update.cc
  animation.cc
  caption_fonts.cc
  compose.cc
  desktop_theme.cc
  desktop_ui.cc
  desktop_window.cc
  display_hdr.cc
  draw_list.cc
  font_face.cc
  font_memory.cc
  glyph_atlas.cc
  glyph_blur.cc
  icons.cc
  input_translator.cc
  interface_fonts.cc
  error_details_layout.cc
  reconnect_layout.cc
  loading_ring.cc
  chapter_gaps.cc
  seek_preview.cc
  caption_look.cc
  layout.cc
  ad_bar.cc
  ad_motion.cc
  menu_layout.cc
  menu_groups.cc
  menu_list.cc
  menu_sheet.cc
  menu_motion.cc
  menu_values.cc
  volume_slider.cc
  menu_paint.cc
  line_pointing.cc
  motion.cc
  overlay_builder.cc
  playback_pressure.cc
  skip_feedback.cc
  statistics_layout.cc
  statistics_paint.cc
  statistics_readings.cc
  statistics_rows.cc
  strings.cc
  style.cc
  system_fallback.cc
  text_shaper.cc
  text_wrap.cc
  theme_animator.cc
  theme_font_stack.cc
  up_next_layout.cc
  up_next_paint.cc
  vector_pose.cc
  video_effects.cc
  window_sizing.cc
  "${_font_source}")
add_library(lux::desktop_ui ALIAS antumbra_desktop_ui)
set_target_properties(antumbra_desktop_ui PROPERTIES
  EXPORT_NAME "lux::desktop_ui")
target_include_directories(antumbra_desktop_ui PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_link_libraries(antumbra_desktop_ui
  PUBLIC
    lux::design_tokens
    umbra::player
    umbra::ui
    umbra::player_ui
    umbra::theme_icons
    umbra::theme_runtime
    penumbra::desktop_port
    SDL3::SDL3
    absl::status
    absl::statusor
  PRIVATE
    umbra::base
    umbra::caption_layout
    umbra::caption_preferences
    umbra::caption_style
    umbra::embedded_themes
    umbra::settings
    umbra::text_analysis
    umbra::observability
    Freetype::Freetype
    SheenBidi::SheenBidi
    PkgConfig::WOFF2DEC
    harfbuzz::harfbuzz
    absl::str_format
    absl::strings)
set_source_files_properties(statistics_readings.cc PROPERTIES
  COMPILE_DEFINITIONS "LUX_VERSION=\"${PROJECT_VERSION}\"")
target_include_directories(antumbra_desktop_ui PRIVATE
  "${PROJECT_SOURCE_DIR}/umbra/pipeline/internal_include")
if(LUX_THEME_RUNTIME_LOADER)
  target_sources(antumbra_desktop_ui PRIVATE runtime_window_theme_store.cc)
  target_link_libraries(antumbra_desktop_ui PRIVATE umbra::theme)
else()
  target_sources(antumbra_desktop_ui PRIVATE window_theme_store.cc)
endif()
if(LUX_BUILD_ADS)
  target_sources(antumbra_desktop_ui PRIVATE desktop_ad_session.cc)
  target_compile_definitions(antumbra_desktop_ui PRIVATE LUX_DESKTOP_ADS)
  target_include_directories(antumbra_desktop_ui PRIVATE
    "${PROJECT_SOURCE_DIR}/umbra/ads/internal_include")
  target_link_libraries(antumbra_desktop_ui PRIVATE umbra::ads_ui)
endif()
if(APPLE)
  target_sources(antumbra_desktop_ui PRIVATE accessibility_bridge_mac.mm
    fullscreen_slide_mac.mm motion_mac.mm window_sizing_mac.mm)
  set_source_files_properties(accessibility_bridge_mac.mm motion_mac.mm
    fullscreen_slide_mac.mm window_sizing_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(antumbra_desktop_ui PRIVATE "-framework AppKit")
endif()
lux_target_options(antumbra_desktop_ui)
install(TARGETS antumbra_desktop_ui EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
