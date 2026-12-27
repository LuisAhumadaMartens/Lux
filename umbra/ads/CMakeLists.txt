add_library(umbra_ad_timeline STATIC ad_clock.cc ad_model_selection.cc
                                      ad_timeline.cc)
add_library(umbra::ad_timeline ALIAS umbra_ad_timeline)
set_target_properties(umbra_ad_timeline PROPERTIES
  EXPORT_NAME "umbra::ad_timeline")
target_include_directories(umbra_ad_timeline PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include"
  "${PROJECT_SOURCE_DIR}/penumbra/interface/internal_include")
target_link_libraries(umbra_ad_timeline
  PUBLIC penumbra::interface
  PRIVATE absl::status absl::statusor absl::strings)
lux_target_options(umbra_ad_timeline)
lux_disable_exceptions(umbra_ad_timeline)
install(TARGETS umbra_ad_timeline EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

if(NOT LUX_BUILD_ADS AND NOT LUX_BUILD_TESTS)
  return()
endif()

add_library(umbra_ads STATIC ad_manager.cc beacon_dispatcher.cc provider.cc
                            interstitial_schedule.cc interstitial_asset_list.cc
                            interstitial_session.cc dash_callbacks.cc
                            interstitial_content_breaks.cc
                            timed_metadata_router.cc
                            vast_tracking.cc
                            obstruction_registry.cc media_file_selector.cc
                            vast_macros.cc vast_parser.cc
                            click_through.cc)
add_library(umbra::ads ALIAS umbra_ads)
set_target_properties(umbra_ads PROPERTIES EXPORT_NAME "umbra::ads")
target_include_directories(umbra_ads PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_include_directories(umbra_ads PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include"
  "${PROJECT_SOURCE_DIR}/penumbra/interface/internal_include")
target_link_libraries(umbra_ads
  PUBLIC umbra::base penumbra::interface
  PRIVATE umbra::ad_timeline umbra::manifest umbra::settings absl::status
          absl::statusor absl::strings)
lux_target_options(umbra_ads)
lux_disable_exceptions(umbra_ads)
if(LUX_BUILD_ADS)
  install(TARGETS umbra_ads EXPORT LuxTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
  install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
endif()
