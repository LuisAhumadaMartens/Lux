add_library(penumbra_android_audio STATIC
  audio_codec_input.cc
  audio_decoder.cc
  audio_sink.cc
  pcm_audio_codec.cc
  thread_audio_pacer.cc)
add_library(penumbra::android_audio ALIAS penumbra_android_audio)
target_include_directories(penumbra_android_audio PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
target_link_libraries(penumbra_android_audio
  PUBLIC penumbra::interface absl::any_invocable absl::status absl::statusor
  PRIVATE umbra::codec Threads::Threads)
lux_target_options(penumbra_android_audio)
lux_disable_exceptions(penumbra_android_audio)

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  target_sources(penumbra_android_audio PRIVATE jni_audio_platform.cc)

  add_library(lux_android_audio_test SHARED EXCLUDE_FROM_ALL
    "${PROJECT_SOURCE_DIR}/test/penumbra_android_audio/instrumented_jni.cc")
  target_include_directories(lux_android_audio_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test")
  set_target_properties(lux_android_audio_test PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
  target_link_libraries(lux_android_audio_test
    PRIVATE penumbra_android_audio penumbra_android_video
    penumbra::reference_player)
  target_link_options(lux_android_audio_test PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,--no-undefined)
  lux_target_options(lux_android_audio_test)
  lux_disable_exceptions(lux_android_audio_test)
endif()
