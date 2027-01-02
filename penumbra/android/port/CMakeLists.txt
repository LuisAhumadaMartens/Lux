add_library(penumbra_android_port STATIC android_port.cc)
add_library(penumbra::android_port ALIAS penumbra_android_port)
target_include_directories(penumbra_android_port PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
target_link_libraries(penumbra_android_port
  PUBLIC penumbra::interface penumbra::android_capability
    penumbra::android_video penumbra::android_audio absl::status
    absl::statusor
  PRIVATE penumbra::android_captions penumbra::reference_player
    penumbra::http_stream penumbra::file_stream absl::strings absl::time)
lux_target_options(penumbra_android_port)
lux_disable_exceptions(penumbra_android_port)

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  target_sources(penumbra_android_port PRIVATE default_port.cc java_runtime.cc)
  target_link_libraries(penumbra_android_port
    PRIVATE penumbra::android_http android log)
endif()
