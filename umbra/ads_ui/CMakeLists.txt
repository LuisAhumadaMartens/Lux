add_library(umbra_ads_ui STATIC ad_ui_bridge.cc)
add_library(umbra::ads_ui ALIAS umbra_ads_ui)
target_include_directories(umbra_ads_ui PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_include_directories(umbra_ads_ui PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../ads/internal_include")
target_link_libraries(umbra_ads_ui
  PUBLIC
    umbra::ads
    umbra::ui
    penumbra::interface)
lux_target_options(umbra_ads_ui)
lux_disable_exceptions(umbra_ads_ui)
