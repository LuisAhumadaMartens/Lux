add_executable(umbra_drm_unittests drm_test.cc)
target_link_libraries(umbra_drm_unittests PRIVATE
  umbra::drm GTest::gtest_main Threads::Threads)
lux_target_options(umbra_drm_unittests)
lux_disable_exceptions(umbra_drm_unittests)
gtest_discover_tests(umbra_drm_unittests
  TEST_PREFIX "umbra_drm_unittests."
  DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 60)

add_executable(umbra_drm_license_unittests
  encrypted_events_test.cc license_wrapping_test.cc license_exchange_test.cc)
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
