add_library(penumbra_android_http STATIC android_http_transport.cc)
add_library(penumbra::android_http ALIAS penumbra_android_http)
target_include_directories(penumbra_android_http PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_android_http
  PUBLIC penumbra::interface absl::status absl::statusor absl::time
  PRIVATE absl::strings)
if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  target_sources(penumbra_android_http PRIVATE jni_http_stack.cc)
endif()
lux_target_options(penumbra_android_http)
lux_disable_exceptions(penumbra_android_http)
