add_library(umbra_ad_ui_translator STATIC ad_ui_translator.cc)
add_library(umbra::ad_ui_translator ALIAS umbra_ad_ui_translator)
set_target_properties(umbra_ad_ui_translator PROPERTIES
  EXPORT_NAME "umbra::ad_ui_translator")
target_include_directories(umbra_ad_ui_translator PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>"
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../ads/include>")
target_link_libraries(umbra_ad_ui_translator
  PUBLIC
    umbra::base
    umbra::ui
    penumbra::interface)
lux_target_options(umbra_ad_ui_translator)
lux_disable_exceptions(umbra_ad_ui_translator)
install(TARGETS umbra_ad_ui_translator EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

if(NOT LUX_BUILD_ADS AND NOT LUX_BUILD_TESTS)
  return()
endif()

add_library(umbra_ads_ui STATIC ad_ui_bridge.cc)
add_library(umbra::ads_ui ALIAS umbra_ads_ui)
target_include_directories(umbra_ads_ui PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_include_directories(umbra_ads_ui PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../ads/internal_include")
target_link_libraries(umbra_ads_ui
  PUBLIC
    umbra::ad_ui_translator
    umbra::ads
    umbra::ui
    penumbra::interface)
lux_target_options(umbra_ads_ui)
lux_disable_exceptions(umbra_ads_ui)
if(LUX_BUILD_ADS)
  set_target_properties(umbra_ads_ui PROPERTIES EXPORT_NAME "umbra::ads_ui")
  install(TARGETS umbra_ads_ui EXPORT LuxTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
