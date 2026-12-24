add_library(penumbra_http_stream STATIC http_byte_stream_provider.cc)
add_library(penumbra::http_stream ALIAS penumbra_http_stream)
target_include_directories(penumbra_http_stream PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/internal_include")
target_link_libraries(penumbra_http_stream
  PUBLIC penumbra::interface absl::status absl::statusor absl::time
  PRIVATE absl::strings)
lux_target_options(penumbra_http_stream)
lux_disable_exceptions(penumbra_http_stream)
