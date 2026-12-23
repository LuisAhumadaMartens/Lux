cmake_minimum_required(VERSION 3.28)
project(LuxLayeringThemeToolLinksFontSubsetter LANGUAGES NONE)
include("${CMAKE_CURRENT_LIST_DIR}/../cli_common.cmake")

add_library(harfbuzz::harfbuzz-subset INTERFACE IMPORTED)
add_library(lux_theme_tool INTERFACE)
set_target_properties(lux_theme_tool PROPERTIES EXPORT_NAME "lux-theme")
target_link_libraries(lux_theme_tool INTERFACE
  penumbra::interface harfbuzz::harfbuzz-subset)
lux_write_link_graph("${CMAKE_BINARY_DIR}/link-graph.tsv")
