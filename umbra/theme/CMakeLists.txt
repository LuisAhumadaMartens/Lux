add_library(umbra_theme STATIC
  bundle.cc
  folder.cc
  svg_attributes.cc
  svg_icon.cc
  svg_path.cc
  svg_shape.cc
  theme_files.cc)
add_library(umbra::theme ALIAS umbra_theme)
set_target_properties(umbra_theme PROPERTIES EXPORT_NAME "umbra::theme")
target_include_directories(umbra_theme PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_link_libraries(umbra_theme
  PUBLIC
    umbra::base
    penumbra::interface
    "$<BUILD_INTERFACE:absl::status>"
    "$<BUILD_INTERFACE:absl::statusor>"
  PRIVATE
    absl::strings)
lux_target_options(umbra_theme)
lux_disable_exceptions(umbra_theme)
install(TARGETS umbra_theme EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
