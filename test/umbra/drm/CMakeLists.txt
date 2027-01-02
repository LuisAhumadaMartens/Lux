add_executable(umbra_drm_unittests drm_test.cc)
target_link_libraries(umbra_drm_unittests PRIVATE
  umbra::drm absl::strings GTest::gtest_main Threads::Threads)
lux_target_options(umbra_drm_unittests)
lux_disable_exceptions(umbra_drm_unittests)
gtest_discover_tests(umbra_drm_unittests
  TEST_PREFIX "umbra_drm_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 60)

add_executable(umbra_drm_license_unittests
  clear_key_test.cc encrypted_events_test.cc hls_sample_aes_test.cc
  license_wrapping_test.cc
  license_exchange_test.cc managed_clear_key_test.cc)
target_link_libraries(umbra_drm_license_unittests PRIVATE
  umbra::drm_license umbra::base_test_support GTest::gtest_main Threads::Threads)
target_include_directories(umbra_drm_license_unittests PRIVATE
  "${PROJECT_SOURCE_DIR}/penumbra/interface/internal_include")
lux_target_options(umbra_drm_license_unittests)
lux_disable_exceptions(umbra_drm_license_unittests)
gtest_discover_tests(umbra_drm_license_unittests
  TEST_PREFIX "umbra_drm_license_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 60)

add_executable(umbra_drm_selection_unittests key_system_selection_test.cc)
target_compile_definitions(umbra_drm_selection_unittests PRIVATE
  LUX_DRM_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_link_libraries(umbra_drm_selection_unittests PRIVATE
  umbra::drm_selection umbra::manifest umbra::codec GTest::gtest_main)
lux_target_options(umbra_drm_selection_unittests)
lux_disable_exceptions(umbra_drm_selection_unittests)
gtest_discover_tests(umbra_drm_selection_unittests
  TEST_PREFIX "umbra_drm_selection_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 60)
