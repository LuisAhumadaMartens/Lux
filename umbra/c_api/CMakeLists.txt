add_library(umbra_c_api STATIC
  c_api.cc host_http_transport.cc playback_report_c_api.cc text_cue_c_api.cc)
add_library(umbra::c_api ALIAS umbra_c_api)
set_target_properties(umbra_c_api PROPERTIES EXPORT_NAME "umbra::c_api")
target_include_directories(umbra_c_api PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_include_directories(umbra_c_api PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../settings/internal_include")
target_include_directories(umbra_c_api PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../player/internal_include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../observability/internal_include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../pipeline/internal_include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../base/internal_include")
target_compile_definitions(umbra_c_api PRIVATE
  "LUX_VERSION=\"${PROJECT_VERSION}\"")
target_link_libraries(umbra_c_api PRIVATE
  umbra::player umbra::settings penumbra::interface
  absl::base absl::status absl::statusor absl::strings absl::time absl::cord)
if(TARGET umbra::player_ui)
  target_sources(umbra_c_api PRIVATE ui_c_api.cc caption_c_api.cc)
  target_link_libraries(umbra_c_api PRIVATE
    umbra::ad_ui_translator umbra::observability umbra::player_ui
    umbra::theme_runtime umbra::embedded_themes umbra::ui)
  if(LUX_THEME_RUNTIME_LOADER)
    target_sources(umbra_c_api PRIVATE runtime_default_theme_store.cc)
    target_link_libraries(umbra_c_api PRIVATE umbra::theme)
  else()
    target_sources(umbra_c_api PRIVATE default_theme_store.cc)
  endif()
else()
  target_sources(umbra_c_api PRIVATE ui_c_api_unsupported.cc)
endif()
lux_target_options(umbra_c_api)
lux_disable_exceptions(umbra_c_api)
install(TARGETS umbra_c_api EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
