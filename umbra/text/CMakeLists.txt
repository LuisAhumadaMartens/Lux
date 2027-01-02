add_library(umbra_caption_layout STATIC caption_avoidance.cc caption_layout.cc)
add_library(umbra::caption_layout ALIAS umbra_caption_layout)
set_target_properties(umbra_caption_layout PROPERTIES
  EXPORT_NAME "umbra::caption_layout")
target_include_directories(umbra_caption_layout PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
lux_target_options(umbra_caption_layout)
lux_disable_exceptions(umbra_caption_layout)
install(TARGETS umbra_caption_layout EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

add_library(umbra_caption_preferences STATIC caption_preferences.cc)
add_library(umbra::caption_preferences ALIAS umbra_caption_preferences)
set_target_properties(umbra_caption_preferences PROPERTIES
  EXPORT_NAME "umbra::caption_preferences")
target_include_directories(umbra_caption_preferences PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_link_libraries(umbra_caption_preferences PRIVATE
  umbra::settings penumbra::interface)
lux_target_options(umbra_caption_preferences)
lux_disable_exceptions(umbra_caption_preferences)
install(TARGETS umbra_caption_preferences EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

function(lux_embed_caption_style name file)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
  file(READ "${file}" _hex HEX)
  string(LENGTH "${_hex}" _hex_length)
  math(EXPR _size "${_hex_length} / 2")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
  set(LUX_CAPTION_STYLE_${name}_SIZE "${_size}" PARENT_SCOPE)
  set(LUX_CAPTION_STYLE_${name}_BYTES "${_bytes}" PARENT_SCOPE)
endfunction()
lux_embed_caption_style(DEFAULT "${PROJECT_SOURCE_DIR}/captions/default.json")
lux_embed_caption_style(SOFT "${PROJECT_SOURCE_DIR}/captions/soft.json")
configure_file(caption_style_default.cc.in
  "${CMAKE_CURRENT_BINARY_DIR}/caption_style_default.cc" @ONLY)

add_library(umbra_caption_style STATIC
  caption_appearance.cc
  caption_style.cc
  caption_style_store.cc
  "${CMAKE_CURRENT_BINARY_DIR}/caption_style_default.cc")
add_library(umbra::caption_style ALIAS umbra_caption_style)
set_target_properties(umbra_caption_style PROPERTIES
  EXPORT_NAME "umbra::caption_style")
target_include_directories(umbra_caption_style PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_link_libraries(umbra_caption_style
  PUBLIC umbra::settings penumbra::interface
  PRIVATE umbra::base)
lux_target_options(umbra_caption_style)
lux_disable_exceptions(umbra_caption_style)
install(TARGETS umbra_caption_style EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

add_library(umbra_text_analysis STATIC
  layout.cc
  vertical_orientation.cc
  vertical_orientation_table.cc)
add_library(umbra::text_analysis ALIAS umbra_text_analysis)
set_target_properties(umbra_text_analysis PROPERTIES
  EXPORT_NAME "umbra::text_analysis")
target_include_directories(umbra_text_analysis PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_link_libraries(umbra_text_analysis PRIVATE
  SheenBidi::SheenBidi
  libunibreak::libunibreak)
lux_target_options(umbra_text_analysis)
lux_disable_exceptions(umbra_text_analysis)
install(TARGETS umbra_text_analysis EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

add_library(umbra_text STATIC png_decoder.cc png_default.cc ttml_parser.cc
  ttml_sample.cc)
add_library(umbra::text ALIAS umbra_text)
target_include_directories(umbra_text PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_link_libraries(umbra_text PUBLIC
  umbra::text_analysis
  umbra::caption_layout
  umbra::player
  umbra::settings
  penumbra::interface
  PRIVATE
  umbra::caption_preferences
  umbra::base)
lux_target_options(umbra_text)
lux_disable_exceptions(umbra_text)
