add_library(penumbra_desktop_http_range STATIC ../http_content_range.cc)
add_library(penumbra::desktop_http_range ALIAS penumbra_desktop_http_range)
target_include_directories(penumbra_desktop_http_range PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
lux_target_options(penumbra_desktop_http_range)

add_library(penumbra_desktop_udp STATIC ../udp_byte_stream_provider.cc)
add_library(penumbra::desktop_udp ALIAS penumbra_desktop_udp)
target_include_directories(penumbra_desktop_udp PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
target_link_libraries(penumbra_desktop_udp
  PUBLIC
    penumbra::interface
    absl::status
    absl::statusor
    absl::time
  PRIVATE
    penumbra::protocol
    absl::strings
    Threads::Threads)
lux_target_options(penumbra_desktop_udp)

find_package(OpenSSL REQUIRED COMPONENTS Crypto)
add_library(penumbra_desktop_crypto STATIC ../openssl_crypto_provider.cc)
add_library(penumbra::desktop_crypto ALIAS penumbra_desktop_crypto)
target_include_directories(penumbra_desktop_crypto PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/../internal_include")
target_link_libraries(penumbra_desktop_crypto
  PUBLIC penumbra::interface
  PRIVATE OpenSSL::Crypto)
lux_target_options(penumbra_desktop_crypto)
