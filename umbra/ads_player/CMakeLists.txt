add_library(umbra_ads_player STATIC ad_break_report.cc timed_metadata_feed.cc)
add_library(umbra::ads_player ALIAS umbra_ads_player)
target_include_directories(umbra_ads_player PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>"
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../ads/internal_include>")
target_link_libraries(umbra_ads_player
  PUBLIC
    umbra::ads
    umbra::player
    penumbra::interface)
lux_target_options(umbra_ads_player)
lux_disable_exceptions(umbra_ads_player)
