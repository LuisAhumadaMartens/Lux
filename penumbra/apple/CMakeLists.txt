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

set(LUX_APPLE_CAPABILITY_SOURCES
  capability_provider.cc
  display_criteria.cc
  notification_observer.mm
  system_platform_probe.mm)
if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
  list(APPEND LUX_APPLE_CAPABILITY_SOURCES tvos_display_manager.mm)
endif()
add_library(penumbra_apple_capability STATIC ${LUX_APPLE_CAPABILITY_SOURCES})
add_library(penumbra::apple_capability ALIAS penumbra_apple_capability)
target_include_directories(penumbra_apple_capability PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_capability
  PUBLIC penumbra::interface absl::status absl::statusor
  PRIVATE "-framework Foundation" "-framework CoreFoundation"
          "-framework CoreMedia" "-framework VideoToolbox"
          "-framework AVFoundation")
if(CMAKE_SYSTEM_NAME MATCHES "^(iOS|tvOS)$")
  target_link_libraries(penumbra_apple_capability PRIVATE "-framework UIKit")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
  target_link_libraries(penumbra_apple_capability PRIVATE "-framework AVKit")
endif()
lux_target_options(penumbra_apple_capability)
target_compile_options(penumbra_apple_capability PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_core_media STATIC core_media_convert.mm)
add_library(penumbra::apple_core_media ALIAS penumbra_apple_core_media)
target_include_directories(penumbra_apple_core_media PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_core_media
  PUBLIC penumbra::interface absl::status absl::statusor
  PRIVATE umbra::codec absl::strings "-framework CoreFoundation" "-framework CoreMedia"
  "-framework CoreVideo")
lux_target_options(penumbra_apple_core_media)
target_compile_options(penumbra_apple_core_media PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_audio STATIC
  audio_session_attachment.mm
  audio_session_controller.cc
  audio_session_notifications.mm
  sample_buffer_audio_output.mm)
add_library(penumbra::apple_audio ALIAS penumbra_apple_audio)
target_include_directories(penumbra_apple_audio PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_audio
  PUBLIC penumbra::interface penumbra::apple_core_media absl::status
  PRIVATE absl::strings "-framework Foundation" "-framework AVFoundation"
  "-framework CoreMedia")
if(CMAKE_SYSTEM_NAME MATCHES "^(iOS|tvOS)$")
  target_sources(penumbra_apple_audio PRIVATE av_audio_session_backend.mm)
  target_link_libraries(penumbra_apple_audio PRIVATE "-framework AVFAudio")
endif()
lux_target_options(penumbra_apple_audio)
target_compile_options(penumbra_apple_audio PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_video STATIC
  sample_buffer_video_feed.cc
  sample_buffer_video_output.mm
  video_output.mm)
add_library(penumbra::apple_video ALIAS penumbra_apple_video)
target_include_directories(penumbra_apple_video PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_video
  PUBLIC penumbra::interface penumbra::apple_core_media absl::status
  PRIVATE absl::strings "-framework Foundation" "-framework AVFoundation"
  "-framework CoreFoundation" "-framework CoreMedia" "-framework QuartzCore"
  "-framework CoreGraphics")
if(CMAKE_SYSTEM_NAME MATCHES "^(iOS|tvOS)$")
  target_link_libraries(penumbra_apple_video PRIVATE "-framework UIKit")
endif()
lux_target_options(penumbra_apple_video)
target_compile_options(penumbra_apple_video PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_player STATIC
  sample_buffer_player.cc
  sample_buffer_session.mm)
add_library(penumbra::apple_player ALIAS penumbra_apple_player)
target_include_directories(penumbra_apple_player PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_player
  PUBLIC penumbra::interface penumbra::apple_core_media penumbra::apple_video
  penumbra::apple_audio penumbra::reference_player absl::status absl::statusor
  absl::time
  PRIVATE "-framework Foundation" "-framework CoreMedia")
lux_target_options(penumbra_apple_player)
target_compile_options(penumbra_apple_player PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_url_player STATIC
  avplayer_error.cc
  avplayer_url_player.mm)
add_library(penumbra::apple_url_player ALIAS penumbra_apple_url_player)
target_include_directories(penumbra_apple_url_player PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_url_player
  PUBLIC penumbra::interface absl::status absl::statusor
  PRIVATE absl::strings "-framework Foundation" "-framework AVFoundation"
  "-framework CoreMedia" "-framework QuartzCore")
lux_target_options(penumbra_apple_url_player)
target_compile_options(penumbra_apple_url_player PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_caption STATIC
  caption_preferences.cc
  system_caption_display_source.mm)
add_library(penumbra::apple_caption ALIAS penumbra_apple_caption)
target_include_directories(penumbra_apple_caption PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_caption
  PUBLIC penumbra::interface
  PRIVATE penumbra::apple_capability "-framework Foundation"
  "-framework MediaAccessibility" "-framework CoreGraphics")
lux_target_options(penumbra_apple_caption)
target_compile_options(penumbra_apple_caption PRIVATE
  "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(penumbra_apple_port STATIC
  apple_port.cc
  default_port.cc
  http_byte_stream_provider.cc)
add_library(penumbra::apple_port ALIAS penumbra_apple_port)
target_include_directories(penumbra_apple_port PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_apple_port
  PUBLIC penumbra::interface penumbra::apple_player penumbra::apple_capability
  penumbra::apple_caption penumbra::apple_http penumbra::apple_url_player
  absl::status absl::statusor absl::time
  PRIVATE absl::strings "-framework CoreFoundation")
lux_target_options(penumbra_apple_port)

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

  add_executable(penumbra_apple_capability_test
    capability_provider_test.cc
    display_criteria_test.cc
    notification_observer_test.mm
    system_platform_probe_test.mm)
  target_compile_definitions(penumbra_apple_capability_test PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\"")
  target_link_libraries(penumbra_apple_capability_test PRIVATE
    penumbra::apple_capability GTest::gtest_main Threads::Threads
    "-framework Foundation")
  lux_target_options(penumbra_apple_capability_test)
  target_compile_options(penumbra_apple_capability_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_capability_test
    TEST_PREFIX "penumbra_apple_capability_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_caption_test
    caption_preferences_test.cc
    system_caption_display_source_test.mm)
  target_link_libraries(penumbra_apple_caption_test PRIVATE
    penumbra::apple_caption GTest::gtest_main Threads::Threads
    "-framework Foundation" "-framework MediaAccessibility"
    "-framework CoreGraphics")
  lux_target_options(penumbra_apple_caption_test)
  target_compile_options(penumbra_apple_caption_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_caption_test
    TEST_PREFIX "penumbra_apple_caption_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_core_media_test core_media_convert_test.mm
    core_media_audio_test.mm
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/test_support.cc")
  target_include_directories(penumbra_apple_core_media_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/demux")
  target_compile_definitions(penumbra_apple_core_media_test PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\""
    "LUX_FALLBACK_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/fallback_demux\"")
  target_link_libraries(penumbra_apple_core_media_test PRIVATE
    penumbra::apple_core_media umbra::demux GTest::gtest_main Threads::Threads
    "-framework CoreFoundation" "-framework CoreMedia"
    "-framework CoreVideo" "-framework VideoToolbox" "-framework AudioToolbox")
  lux_target_options(penumbra_apple_core_media_test)
  target_compile_options(penumbra_apple_core_media_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_core_media_test
    TEST_PREFIX "penumbra_apple_core_media_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_audio_test
    audio_session_attachment_test.mm
    audio_session_controller_test.cc
    audio_session_notifications_test.mm
    sample_buffer_audio_output_test.mm)
  target_link_libraries(penumbra_apple_audio_test PRIVATE
    penumbra::apple_audio GTest::gtest_main Threads::Threads
    "-framework Foundation" "-framework CoreMedia" "-framework AVFoundation")
  lux_target_options(penumbra_apple_audio_test)
  target_compile_options(penumbra_apple_audio_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_audio_test
    TEST_PREFIX "penumbra_apple_audio_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_url_player_test
    avplayer_error_test.cc
    avplayer_url_player_test.mm)
  target_compile_definitions(penumbra_apple_url_player_test PRIVATE
    "LUX_HLS_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/web/hls_controls\"")
  target_link_libraries(penumbra_apple_url_player_test PRIVATE
    penumbra::apple_url_player penumbra::conformance_kit
    penumbra::conformance_main lux_test::fake_port umbra::base_test_support
    umbra::player umbra::pipeline penumbra::apple_port
    GTest::gtest Threads::Threads "-framework Foundation"
    "-framework AVFoundation" "-framework CoreMedia")
  lux_target_options(penumbra_apple_url_player_test)
  target_compile_options(penumbra_apple_url_player_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_url_player_test
    TEST_PREFIX "penumbra_apple_url_player_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_video_test
    sample_buffer_video_feed_test.cc
    sample_buffer_video_output_test.mm
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/test_support.cc")
  target_include_directories(penumbra_apple_video_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/demux")
  target_compile_definitions(penumbra_apple_video_test PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\"")
  target_link_libraries(penumbra_apple_video_test PRIVATE
    penumbra::apple_video umbra::demux GTest::gtest_main Threads::Threads
    "-framework Foundation" "-framework CoreFoundation" "-framework CoreMedia"
    "-framework AVFoundation")
  lux_target_options(penumbra_apple_video_test)
  target_compile_options(penumbra_apple_video_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_video_test
    TEST_PREFIX "penumbra_apple_video_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_player_test
    sample_buffer_player_test.cc
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/test_support.cc")
  target_include_directories(penumbra_apple_player_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/demux")
  target_compile_definitions(penumbra_apple_player_test PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\"")
  target_link_libraries(penumbra_apple_player_test PRIVATE
    penumbra::apple_player umbra::demux GTest::gtest_main Threads::Threads
    "-framework Foundation" "-framework CoreFoundation" "-framework CoreMedia"
    "-framework AVFoundation")
  lux_target_options(penumbra_apple_player_test)
  target_compile_options(penumbra_apple_player_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_player_test
    TEST_PREFIX "penumbra_apple_player_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_port_test
    apple_port_test.cc
    http_byte_stream_provider_test.cc
    loopback_http_server.cc
    video_output_test.mm
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/test_support.cc")
  target_include_directories(penumbra_apple_port_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/demux")
  target_compile_definitions(penumbra_apple_port_test PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\"")
  target_link_libraries(penumbra_apple_port_test PRIVATE
    penumbra::apple_port umbra::demux GTest::gmock GTest::gtest_main
    Threads::Threads "-framework Foundation" "-framework CoreFoundation"
    "-framework CoreMedia" "-framework AVFoundation" "-framework QuartzCore"
    "-framework CoreGraphics")
  lux_target_options(penumbra_apple_port_test)
  target_compile_options(penumbra_apple_port_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  gtest_discover_tests(penumbra_apple_port_test
    TEST_PREFIX "penumbra_apple_port_test."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_conformance_test
    apple_conformance_test.cc
    loopback_http_server.cc
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/test_support.cc")
  target_include_directories(penumbra_apple_conformance_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/demux"
    "${PROJECT_SOURCE_DIR}/test/penumbra_conformance/include")
  target_compile_definitions(penumbra_apple_conformance_test PRIVATE
    "LUX_DECODE_FIXTURE_DIR=\"${PROJECT_SOURCE_DIR}/test/fixtures/decode\"")
  target_link_libraries(penumbra_apple_conformance_test PRIVATE
    penumbra::apple_port penumbra::conformance_kit penumbra::conformance_main
    umbra::base_test_support umbra::demux GTest::gtest Threads::Threads
    absl::strings
    "-framework Foundation" "-framework CoreFoundation" "-framework CoreMedia"
    "-framework AVFoundation")
  lux_target_options(penumbra_apple_conformance_test)
  gtest_discover_tests(penumbra_apple_conformance_test
    TEST_PREFIX "penumbra_apple_conformance."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 300)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(lux_apple_emulator_arguments)
  foreach(part IN LISTS CMAKE_CROSSCOMPILING_EMULATOR)
    list(APPEND lux_apple_emulator_arguments "--emulator=${part}")
  endforeach()
  add_test(NAME penumbra_apple_conformance_report
    COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/test/penumbra_conformance/check_report.py"
      --executable "$<TARGET_FILE:penumbra_apple_conformance_test>"
      ${lux_apple_emulator_arguments}
      --output "${CMAKE_CURRENT_BINARY_DIR}/apple_port_conformance_report.json"
      --port AppleSampleBuffer
      --port AppleSoftwareVideo
      --ran AppleSoftwareVideo:LifecycleConformance
      --ran AppleSoftwareVideo:SeekTicketConformance
      --ran AppleSoftwareVideo:CapabilityConformance
      --ran AppleSoftwareVideo:PresentationConformance
      --ran AppleSoftwareVideo:ErrorReportingConformance
      --ran AppleSampleBuffer:LifecycleConformance
      --ran AppleSampleBuffer:SeekTicketConformance
      --ran AppleSampleBuffer:CapabilityConformance
      --ran AppleSampleBuffer:PresentationConformance
      --ran AppleSampleBuffer:ErrorReportingConformance
      --ran AppleSampleBuffer:TransportConformance:ProviderReturnsOneSharedTransport
      --ran AppleSampleBuffer:TransportConformance:StartRejectsInvalidRequests
      --ran AppleSampleBuffer:TransportConformance:HeadPrecedesTheBodyAndOneCompletionEndsIt
      --ran AppleSampleBuffer:TransportConformance:ArrivalTimesNeverDecrease
      --ran AppleSampleBuffer:TransportConformance:MetricsDeclareTheTimingPrecision
      --ran AppleSampleBuffer:TransportConformance:AnHttpErrorStatusIsAResponse
      --ran AppleSampleBuffer:TransportConformance:ATransportFailureEndsWithOneError
      --ran AppleSampleBuffer:TransportConformance:ConcurrentRequestsCompleteIndependently
      --ran AppleSampleBuffer:TransportConformance:CancelIsIdempotentAndEndsPauseAndResume
      --ran AppleSampleBuffer:TransportConformance:PauseHoldsTheBodyAndResumeDeliversItIntact
      --ran AppleSampleBuffer:TransportConformance:AFinishedRequestRejectsPauseAndResume
      --ran AppleSampleBuffer:TransportConformance:StopIsTheCallbackBarrier
      --ran AppleSampleBuffer:StreamProviderConformance:CatalogueRegistersWithTheSchemeRegistry
      --ran AppleSampleBuffer:StreamProviderConformance:ByteStreamDeliversFixtureInOrder
      --ran AppleSampleBuffer:StreamProviderConformance:ByteStreamHonoursRanges
      --ran AppleSampleBuffer:StreamProviderConformance:ByteStreamReportsMissingFixtureOnce)
  set_tests_properties(penumbra_apple_conformance_report PROPERTIES TIMEOUT 300)

  add_executable(penumbra_apple_http_integration_test
    http_fixture_server.mm
    http_integration_test.cc
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/mp4_builder.cc"
    "${PROJECT_SOURCE_DIR}/test/umbra/demux/test_support.cc")
  target_include_directories(penumbra_apple_http_integration_test PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/demux"
    "${PROJECT_SOURCE_DIR}/test/umbra/fetch")
  target_link_libraries(penumbra_apple_http_integration_test PRIVATE
    penumbra::apple_port umbra::source umbra::fetch umbra::manifest
    umbra::demux umbra::base umbra::base_test_support lux_test::fake_port
    GTest::gtest_main Threads::Threads absl::status absl::statusor
    absl::strings absl::time "-framework Foundation" "-framework Network"
    "-framework Security")
  lux_target_options(penumbra_apple_http_integration_test)
  target_compile_options(penumbra_apple_http_integration_test PRIVATE
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  set(lux_apple_tls_simulator)
  list(LENGTH CMAKE_CROSSCOMPILING_EMULATOR lux_apple_emulator_length)
  if(lux_apple_emulator_length EQUAL 4)
    list(SUBLIST CMAKE_CROSSCOMPILING_EMULATOR 0 3 lux_apple_emulator_launcher)
    if(lux_apple_emulator_launcher STREQUAL "xcrun;simctl;spawn")
      list(GET CMAKE_CROSSCOMPILING_EMULATOR 3 lux_apple_tls_simulator)
    endif()
  endif()
  if(lux_apple_tls_simulator)
    set(lux_apple_tls_fixture_dir "${CMAKE_CURRENT_BINARY_DIR}/tls_fixture")
    target_compile_definitions(penumbra_apple_http_integration_test PRIVATE
      "LUX_APPLE_TLS_FIXTURE_DIR=\"${lux_apple_tls_fixture_dir}\"")
    add_test(NAME penumbra_apple_tls_fixture
      COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tools/apple/tls_fixture.py"
        --output "${lux_apple_tls_fixture_dir}"
        --simulator "${lux_apple_tls_simulator}")
    set_tests_properties(penumbra_apple_tls_fixture PROPERTIES
      FIXTURES_SETUP lux_apple_tls_fixture TIMEOUT 120)
    gtest_discover_tests(penumbra_apple_http_integration_test
      TEST_PREFIX "penumbra_apple_http_integration_test."
      DISCOVERY_TIMEOUT 60
      PROPERTIES FIXTURES_REQUIRED lux_apple_tls_fixture TIMEOUT 300)
  else()
    gtest_discover_tests(penumbra_apple_http_integration_test
      TEST_PREFIX "penumbra_apple_http_integration_test."
      DISCOVERY_TIMEOUT 60
      PROPERTIES TIMEOUT 300)
  endif()

  add_custom_target(penumbra_apple_tests)
  get_property(lux_apple_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  foreach(target IN LISTS lux_apple_targets)
    get_target_property(lux_apple_target_type ${target} TYPE)
    if(lux_apple_target_type STREQUAL "EXECUTABLE")
      add_dependencies(penumbra_apple_tests ${target})
    endif()
  endforeach()
endif()
