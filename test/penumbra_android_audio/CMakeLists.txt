add_executable(penumbra_android_audio_test
  audio_codec_input_test.cc
  audio_decoder_test.cc
  audio_sink_test.cc
  thread_audio_pacer_test.cc)
target_include_directories(penumbra_android_audio_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${PROJECT_SOURCE_DIR}/test")
target_link_libraries(penumbra_android_audio_test PRIVATE
  penumbra_android_audio penumbra_android_video penumbra::reference_player
  umbra::codec GTest::gtest_main)
lux_target_options(penumbra_android_audio_test)
gtest_discover_tests(penumbra_android_audio_test
  TEST_PREFIX "penumbra_android_audio_test.")
