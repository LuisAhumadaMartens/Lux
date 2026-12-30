add_executable(umbra_player_ui_unittests
  caption_frame_test.cc
  damaged_media_ui_test.cc
  player_ui_adapter_test.cc
  theme_presentation_test.cc
  ../demux/mkv_builder.cc
  ../demux/mp4_builder.cc
  ../source/fake_data_source.cc)
target_link_libraries(umbra_player_ui_unittests PRIVATE
  umbra::player_ui umbra::ui umbra::text umbra::theme umbra::demux
  lux_test::player_fixture
  GTest::gtest_main)
target_include_directories(umbra_player_ui_unittests PRIVATE
  "${PROJECT_SOURCE_DIR}/umbra/player/internal_include"
  "${PROJECT_SOURCE_DIR}/test/umbra/demux"
  "${PROJECT_SOURCE_DIR}/test/umbra/source"
  "${PROJECT_SOURCE_DIR}/test/umbra/theme")
target_compile_definitions(umbra_player_ui_unittests PRIVATE
  LUX_CAPTION_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/caption_golden"
  LUX_THEME_FIXTURES="${PROJECT_SOURCE_DIR}/tools/design/fixtures")
lux_target_options(umbra_player_ui_unittests)
lux_disable_exceptions(umbra_player_ui_unittests)
gtest_discover_tests(umbra_player_ui_unittests
  TEST_PREFIX "umbra_player_ui_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 300)

if(LUX_PORT STREQUAL "desktop")
  add_executable(umbra_player_ui_playback_tests drag_seek_playback_test.cc)
  target_link_libraries(umbra_player_ui_playback_tests PRIVATE
    lux::player umbra::player_ui umbra::ui GTest::gtest_main)
  target_compile_definitions(umbra_player_ui_playback_tests PRIVATE
    LUX_DRAG_SEEK_CLIP="file://${PROJECT_SOURCE_DIR}/test/fixtures/web/dash_seek/manifest.mpd")
  lux_target_options(umbra_player_ui_playback_tests)
  lux_disable_exceptions(umbra_player_ui_playback_tests)
  gtest_discover_tests(umbra_player_ui_playback_tests
    TEST_PREFIX "umbra_player_ui_playback_tests."
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
endif()
