add_executable(penumbra_protocol_test
  amf0_test.cc
  clock_recovery_test.cc
  jitter_buffer_test.cc
<<<<<<< HEAD
  rtmp_test.cc
  rtp_packet_test.cc)
=======
  rtp_depacketiser_test.cc
  rtp_packet_test.cc
  rtp_track_receiver_test.cc
  rtsp_auth_test.cc
  rtsp_client_test.cc
  rtsp_message_test.cc
  sdp_test.cc)
>>>>>>> origin/main
target_link_libraries(penumbra_protocol_test PRIVATE
  penumbra::protocol
  GTest::gtest_main)
lux_target_options(penumbra_protocol_test)
gtest_discover_tests(penumbra_protocol_test
  TEST_PREFIX "penumbra_protocol_test.")
