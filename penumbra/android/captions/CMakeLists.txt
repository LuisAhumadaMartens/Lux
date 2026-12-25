add_library(penumbra_android_captions STATIC
  caption_preference_provider.cc
  caption_settings.cc)
add_library(penumbra::android_captions ALIAS penumbra_android_captions)
target_include_directories(penumbra_android_captions PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
target_link_libraries(penumbra_android_captions
  PUBLIC penumbra::interface absl::status absl::statusor)
lux_target_options(penumbra_android_captions)
lux_disable_exceptions(penumbra_android_captions)

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  target_sources(penumbra_android_captions PRIVATE
    jni_caption_settings_source.cc)

  add_library(lux_android_captions_test SHARED EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/test/penumbra_android_captions/instrumented_jni.cc")
  set_target_properties(lux_android_captions_test PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
  target_link_libraries(lux_android_captions_test
    PRIVATE penumbra_android_captions)
  target_link_options(lux_android_captions_test PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,--no-undefined)
  lux_target_options(lux_android_captions_test)
  lux_disable_exceptions(lux_android_captions_test)
endif()
