cmake_minimum_required(VERSION 3.28)
project(LuxLayeringPlayerLinksThemeTool LANGUAGES NONE)
include("${CMAKE_CURRENT_LIST_DIR}/../cli_common.cmake")

add_library(lux_theme_tool INTERFACE)
target_link_libraries(lux_player INTERFACE lux_theme_tool)
lux_write_link_graph("${CMAKE_BINARY_DIR}/link-graph.tsv")
