include("${PROJECT_SOURCE_DIR}/cmake/LuxLayering.cmake")

add_library(lux_android_jni SHARED
  lux_jni.cc
  jni_runtime.cc
  player_bindings.cc
  track_bindings.cc
  ad_bindings.cc
  ad_time_mapping_bindings.cc
  signal_bindings.cc
  ui_bindings.cc
  theme_bindings.cc
  http_transport_bindings.cc)
set_target_properties(lux_android_jni PROPERTIES
  OUTPUT_NAME lux
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
  LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/liblux.map")
target_link_libraries(lux_android_jni PRIVATE umbra::c_api android)
if(LUX_PORT STREQUAL "android")
  target_link_libraries(lux_android_jni PRIVATE penumbra::android_port)
  target_compile_definitions(lux_android_jni PRIVATE LUX_ANDROID_PORT=1)
endif()
target_link_options(lux_android_jni PRIVATE
  -Wl,-z,max-page-size=16384
  -Wl,--gc-sections
  -Wl,--icf=safe
  -Wl,--exclude-libs,ALL
  "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/liblux.map"
  -Wl,--no-undefined)
lux_target_options(lux_android_jni)
lux_disable_exceptions(lux_android_jni)

cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}"
  CALL lux_write_link_graph
  "${PROJECT_BINARY_DIR}/layering/link-graph-$<CONFIG>.tsv")
