cmake_minimum_required(VERSION 3.28)
project(LuxLayeringPlayerReachesFontSubsetter LANGUAGES NONE)
include("${CMAKE_CURRENT_LIST_DIR}/../cli_common.cmake")

add_library(harfbuzz::harfbuzz-subset INTERFACE IMPORTED)
target_link_libraries(penumbra_desktop INTERFACE harfbuzz::harfbuzz-subset)
lux_write_link_graph("${CMAKE_BINARY_DIR}/link-graph.tsv")
