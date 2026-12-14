add_library(penumbra_protocol STATIC
  amf0.cc
  clock_recovery.cc
  digest_hash.cc
  jitter_buffer.cc
<<<<<<< HEAD
  rtmp.cc
  rtp_packet.cc)
=======
  rtp_depacketiser.cc
  rtp_packet.cc
  rtp_track_receiver.cc
  rtsp_auth.cc
  rtsp_client.cc
  rtsp_message.cc
  sdp.cc)
>>>>>>> origin/main
add_library(penumbra::protocol ALIAS penumbra_protocol)
set_target_properties(penumbra_protocol PROPERTIES
  EXPORT_NAME "penumbra::protocol")
target_include_directories(penumbra_protocol PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
lux_target_options(penumbra_protocol)
lux_disable_exceptions(penumbra_protocol)
install(TARGETS penumbra_protocol EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
