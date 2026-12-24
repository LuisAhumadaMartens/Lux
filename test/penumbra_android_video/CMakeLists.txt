add_executable(penumbra_android_video_test
  codec_input_test.cc
  decoder_chain_test.cc
  thread_codec_sequence_test.cc
  video_decoder_test.cc
  video_sink_test.cc)
target_include_directories(penumbra_android_video_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(penumbra_android_video_test PRIVATE
  penumbra_android_video penumbra::reference_player umbra::codec
  GTest::gtest_main)
lux_target_options(penumbra_android_video_test)
gtest_discover_tests(penumbra_android_video_test
  TEST_PREFIX "penumbra_android_video_test.")
