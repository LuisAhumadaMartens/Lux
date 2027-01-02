add_library(penumbra_android_video STATIC
  codec_input.cc
  output_lease.cc
  thread_codec_sequence.cc
  video_decoder.cc
  video_output.cc
  video_sink.cc)
add_library(penumbra::android_video ALIAS penumbra_android_video)
target_include_directories(penumbra_android_video PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
target_link_libraries(penumbra_android_video
  PUBLIC penumbra::interface absl::any_invocable absl::status absl::statusor
  PRIVATE umbra::codec Threads::Threads)
lux_target_options(penumbra_android_video)
lux_disable_exceptions(penumbra_android_video)

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  target_sources(penumbra_android_video PRIVATE jni_video_platform.cc)
  target_link_libraries(penumbra_android_video PRIVATE android)

  add_library(lux_android_video_test SHARED EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/test/penumbra_android_video/instrumented_jni.cc")
  target_include_directories(lux_android_video_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test")
  set_target_properties(lux_android_video_test PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
  target_link_libraries(lux_android_video_test
    PRIVATE penumbra_android_video penumbra::reference_player android)
  target_link_options(lux_android_video_test PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,--no-undefined)
  lux_target_options(lux_android_video_test)
  lux_disable_exceptions(lux_android_video_test)
endif()
