add_library(penumbra_file_stream STATIC file_byte_stream_provider.cc)
add_library(penumbra::file_stream ALIAS penumbra_file_stream)
target_include_directories(penumbra_file_stream PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal_include>")
target_link_libraries(penumbra_file_stream
  PUBLIC
    penumbra::interface
    absl::status
    absl::statusor
  PRIVATE
    absl::strings
    absl::time
    Threads::Threads)
lux_target_options(penumbra_file_stream)
install(TARGETS penumbra_file_stream EXPORT LuxTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
