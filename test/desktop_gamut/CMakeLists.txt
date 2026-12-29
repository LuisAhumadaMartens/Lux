add_executable(desktop_display_gamut_test display_gamut_test.cc)
target_link_libraries(desktop_display_gamut_test PRIVATE GTest::gtest_main)
if(WIN32)
  target_sources(desktop_display_gamut_test PRIVATE
    "${PROJECT_SOURCE_DIR}/penumbra/desktop/video/display_gamut.cc"
    "${PROJECT_SOURCE_DIR}/penumbra/desktop/video/display_gamut_windows.cc")
  target_include_directories(desktop_display_gamut_test PRIVATE
    "${PROJECT_SOURCE_DIR}/penumbra/desktop/internal_include")
  target_link_libraries(desktop_display_gamut_test PRIVATE
    penumbra::interface dxgi dxguid)
else()
  target_link_libraries(desktop_display_gamut_test PRIVATE
    penumbra::desktop_port)
endif()
lux_target_options(desktop_display_gamut_test)
gtest_discover_tests(desktop_display_gamut_test
  TEST_PREFIX "desktop_display_gamut_test.")
