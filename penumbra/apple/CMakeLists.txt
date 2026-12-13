add_library(penumbra_apple_http STATIC url_session_http_transport.mm)
add_library(penumbra::apple_http ALIAS penumbra_apple_http)
target_include_directories(penumbra_apple_http PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_http
  PUBLIC penumbra::interface absl::status absl::statusor absl::time
  PRIVATE absl::strings "-framework Foundation")
lux_target_options(penumbra_apple_http)
target_compile_options(penumbra_apple_http PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_core_media STATIC core_media_convert.mm)
add_library(penumbra::apple_core_media ALIAS penumbra_apple_core_media)
target_include_directories(penumbra_apple_core_media PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_core_media
  PUBLIC penumbra::interface absl::status absl::statusor
  PRIVATE absl::strings "-framework CoreFoundation" "-framework CoreMedia")
lux_target_options(penumbra_apple_core_media)
target_compile_options(penumbra_apple_core_media PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_now_playing STATIC
  now_playing_controller.cc
  picture_in_picture_model.cc
  media_player_now_playing_backend.mm
  sample_buffer_picture_in_picture.mm)
add_library(penumbra::apple_now_playing ALIAS penumbra_apple_now_playing)
target_include_directories(penumbra_apple_now_playing PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_now_playing
  PRIVATE "-framework Foundation" "-framework MediaPlayer"
  "-framework AVFoundation" "-framework AVKit" "-framework CoreMedia")
lux_target_options(penumbra_apple_now_playing)
target_compile_options(penumbra_apple_now_playing PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

if(LUX_BUILD_TESTS)
  add_executable(penumbra_apple_http_test url_session_http_transport_test.mm)
  target_link_libraries(penumbra_apple_http_test PRIVATE
    penumbra::apple_http GTest::gtest_main Threads::Threads)
  lux_target_options(penumbra_apple_http_test)
  target_compile_options(penumbra_apple_http_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_http_test
    TEST_PREFIX "penumbra_apple_http_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_core_media_test core_media_convert_test.mm
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/test_support.cc")
  target_include_directories(penumbra_apple_core_media_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/demux")
  target_compile_definitions(penumbra_apple_core_media_test PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\"")
  target_link_libraries(penumbra_apple_core_media_test PRIVATE
    penumbra::apple_core_media umbra::demux GTest::gtest_main Threads::Threads
    "-framework CoreFoundation" "-framework CoreMedia"
    "-framework CoreVideo" "-framework VideoToolbox")
  lux_target_options(penumbra_apple_core_media_test)
  target_compile_options(penumbra_apple_core_media_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_core_media_test
    TEST_PREFIX "penumbra_apple_core_media_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_now_playing_test
    now_playing_controller_test.cc
    picture_in_picture_model_test.cc
    media_player_now_playing_backend_test.mm
    sample_buffer_picture_in_picture_test.mm)
  target_link_libraries(penumbra_apple_now_playing_test PRIVATE
    penumbra::apple_now_playing GTest::gtest_main Threads::Threads
    "-framework Foundation" "-framework MediaPlayer" "-framework AVFoundation"
    "-framework AVKit" "-framework CoreMedia")
  lux_target_options(penumbra_apple_now_playing_test)
  target_compile_options(penumbra_apple_now_playing_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_now_playing_test
    TEST_PREFIX "penumbra_apple_now_playing_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)
endif()
