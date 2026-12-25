add_library(penumbra_android_capability STATIC
  capability_provider.cc
  media_codec_profiles.cc
  probe_report.cc)
add_library(penumbra::android_capability ALIAS penumbra_android_capability)
target_include_directories(penumbra_android_capability PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
target_link_libraries(penumbra_android_capability
  PUBLIC penumbra::interface penumbra::reference_player absl::status
    absl::statusor
  PRIVATE absl::strings)
lux_target_options(penumbra_android_capability)
lux_disable_exceptions(penumbra_android_capability)

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  target_sources(penumbra_android_capability PRIVATE jni_platform_probe.cc)

  add_library(lux_android_capability_test SHARED EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/test/penumbra_android_capability/instrumented_jni.cc")
  set_target_properties(lux_android_capability_test PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
  target_link_libraries(lux_android_capability_test
    PRIVATE penumbra_android_capability)
  target_link_options(lux_android_capability_test PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,--no-undefined)
  lux_target_options(lux_android_capability_test)
  lux_disable_exceptions(lux_android_capability_test)
endif()
