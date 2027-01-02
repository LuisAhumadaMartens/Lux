add_library(umbra_drm STATIC drm.cc)
add_library(umbra::drm ALIAS umbra_drm)
set_target_properties(umbra_drm PROPERTIES EXPORT_NAME "umbra::drm")
target_include_directories(umbra_drm PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_link_libraries(umbra_drm PUBLIC umbra::base penumbra::interface)
lux_target_options(umbra_drm)
lux_disable_exceptions(umbra_drm)
install(TARGETS umbra_drm EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

add_library(umbra_drm_license STATIC
  clear_key.cc encrypted_events.cc license_exchange.cc license_wrapping.cc
  managed_clear_key.cc
  hls_sample_aes.cc sample_decryption.cc)
add_library(umbra::drm_license ALIAS umbra_drm_license)
set_target_properties(umbra_drm_license PROPERTIES
  EXPORT_NAME "umbra::drm_license")
target_include_directories(umbra_drm_license PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_include_directories(umbra_drm_license PRIVATE
  "${PROJECT_SOURCE_DIR}/penumbra/interface/internal_include")
target_link_libraries(umbra_drm_license
  PUBLIC umbra::drm umbra::fetch umbra::settings
  PRIVATE umbra::codec absl::strings)
lux_target_options(umbra_drm_license)
lux_disable_exceptions(umbra_drm_license)
install(TARGETS umbra_drm_license EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

add_library(umbra_drm_selection STATIC key_system_selection.cc)
add_library(umbra::drm_selection ALIAS umbra_drm_selection)
target_include_directories(umbra_drm_selection PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_link_libraries(umbra_drm_selection
  PUBLIC umbra::manifest_model umbra::settings
  PRIVATE umbra::codec absl::strings)
lux_target_options(umbra_drm_selection)
lux_disable_exceptions(umbra_drm_selection)
