add_executable(lux_c_api_consumer
  c_api_consumer.c c_api_http_transport_test.cc c_api_test.cc
  c_api_video_output_test.cc)
set_target_properties(lux_c_api_consumer PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF)
lux_target_options(lux_c_api_consumer)
lux_disable_exceptions(lux_c_api_consumer)
target_link_libraries(lux_c_api_consumer PRIVATE
  umbra::c_api umbra::manifest umbra::observability lux_test::fake_port
  lux_test::fake_sample_source lux_test::api_conformance_ad_timeline
  GTest::gtest_main)
if(LUX_PORT STREQUAL "desktop")
  target_sources(lux_c_api_consumer PRIVATE c_api_playback_consumer.c)
  target_link_libraries(lux_c_api_consumer PRIVATE
    lux::player umbra::base_test_support umbra::source)
  target_include_directories(lux_c_api_consumer PRIVATE
    "${PROJECT_SOURCE_DIR}/penumbra/desktop/internal_include")
  target_compile_definitions(lux_c_api_consumer PRIVATE
    LUX_C_API_DESKTOP_PLAYBACK=1
    LUX_PROGRESSIVE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/test/umbra/demux/fixtures")
elseif(LUX_PORT STREQUAL "apple")
  target_link_libraries(lux_c_api_consumer PRIVATE penumbra::apple_port)
endif()
target_include_directories(lux_c_api_consumer PRIVATE
  "${PROJECT_SOURCE_DIR}/umbra/c_api/internal_include"
  "${PROJECT_SOURCE_DIR}/umbra/player/include"
  "${PROJECT_SOURCE_DIR}/umbra/player/internal_include"
  "${PROJECT_SOURCE_DIR}/umbra/pipeline/internal_include"
  "${PROJECT_SOURCE_DIR}/test/penumbra_interface"
  "${PROJECT_SOURCE_DIR}/test/umbra/pipeline")
lux_target_options(lux_c_api_consumer)
gtest_discover_tests(lux_c_api_consumer
  TEST_PREFIX "lux_c_api_consumer."
  PROPERTIES LABELS integration DISCOVERY_TIMEOUT 60)
if(TARGET umbra::player_ui)
  target_sources(lux_c_api_consumer PRIVATE
    c_api_caption_test.cc c_api_theme_test.cc c_api_ui_consumer.c
    c_api_ui_test.cc theme_guide_sample.c)
  target_link_libraries(lux_c_api_consumer PRIVATE
    umbra::theme umbra::ui lux::design_tokens)
  target_include_directories(lux_c_api_consumer PRIVATE
    "${PROJECT_SOURCE_DIR}/test/umbra/theme")
  target_compile_definitions(lux_c_api_consumer PRIVATE
    LUX_THEME_FIXTURES="${PROJECT_SOURCE_DIR}/tools/design/fixtures"
    LUX_OFFICIAL_THEMES="${PROJECT_SOURCE_DIR}/themes"
    LUX_TEST_THEME_RUNTIME_LOADER=$<BOOL:${LUX_THEME_RUNTIME_LOADER}>
    LUX_TEST_THEME_SIGNATURES=$<BOOL:${LUX_THEME_SIGNATURES}>)
  if(LUX_THEME_FONTS)
    target_link_libraries(lux_c_api_consumer PRIVATE umbra::theme_font_sanitiser)
    target_compile_definitions(lux_c_api_consumer PRIVATE
      LUX_FONT_TEST_ASSETS="${PROJECT_SOURCE_DIR}/test")
  endif()
endif()

if(TARGET umbra::player_ui AND LUX_PORT STREQUAL "desktop" AND CMAKE_NM
    AND NOT MSVC AND NOT CMAKE_CROSSCOMPILING)
  add_executable(lux_theme_player_symbols
    "${PROJECT_SOURCE_DIR}/test/build/themes/player_symbols.c")
  set_target_properties(lux_theme_player_symbols PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    LINKER_LANGUAGE CXX)
  lux_target_options(lux_theme_player_symbols)
  target_link_libraries(lux_theme_player_symbols PRIVATE
    umbra::c_api lux::player)
  if(LUX_THEME_RUNTIME_LOADER)
    set(_symbols_test lux_theme_player.runtime_theme_parser)
  else()
    set(_symbols_test lux_theme_player.no_theme_parser)
  endif()
  add_test(NAME ${_symbols_test}
    COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}"
      "-DBINARY=$<TARGET_FILE:lux_theme_player_symbols>"
      "-DRUNTIME_LOADER=${LUX_THEME_RUNTIME_LOADER}" "-DTHEME_FONTS=${LUX_THEME_FONTS}"
      "-DTHEME_SIGNATURES=${LUX_THEME_SIGNATURES}" -P
      "${PROJECT_SOURCE_DIR}/test/build/themes/check_player_symbols.cmake")
  set_tests_properties(${_symbols_test} PROPERTIES LABELS unit)
endif()

add_executable(lux_c_api_ui_unsupported_test
  c_api_ui_unsupported_test.cc
  "${PROJECT_SOURCE_DIR}/umbra/c_api/ui_c_api_unsupported.cc")
target_include_directories(lux_c_api_ui_unsupported_test PRIVATE
  "${PROJECT_SOURCE_DIR}/umbra/c_api/include"
  "${PROJECT_SOURCE_DIR}/umbra/c_api/internal_include")
target_link_libraries(lux_c_api_ui_unsupported_test PRIVATE
  umbra::player GTest::gtest_main)
lux_target_options(lux_c_api_ui_unsupported_test)
lux_disable_exceptions(lux_c_api_ui_unsupported_test)
gtest_discover_tests(lux_c_api_ui_unsupported_test
  TEST_PREFIX "lux_c_api_ui_unsupported_test."
  DISCOVERY_TIMEOUT 60)
