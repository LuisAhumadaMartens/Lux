cmake_minimum_required(VERSION 3.28)
project(LuxLayeringPipelineReachesManifestParsers LANGUAGES NONE)
include("${CMAKE_CURRENT_LIST_DIR}/../common.cmake")

layering_fixture_library(umbra_manifest umbra::manifest)
layering_fixture_library(umbra_helper umbra::helper)
layering_fixture_library(umbra_pipeline umbra::pipeline)
target_link_libraries(umbra_helper INTERFACE umbra::manifest)
target_link_libraries(umbra_pipeline INTERFACE umbra::helper)

lux_write_link_graph("${CMAKE_BINARY_DIR}/link-graph.tsv")
