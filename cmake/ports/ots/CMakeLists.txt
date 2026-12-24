cmake_minimum_required(VERSION 3.25)
project(ots LANGUAGES CXX VERSION ${OTS_VERSION})

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

find_package(ZLIB REQUIRED)
find_package(unofficial-brotli CONFIG REQUIRED)
find_library(WOFF2DEC_LIBRARY NAMES woff2dec REQUIRED)
find_library(WOFF2COMMON_LIBRARY NAMES woff2common REQUIRED)
find_path(WOFF2_INCLUDE_DIR woff2/decode.h REQUIRED)

file(GLOB OTS_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc")
list(FILTER OTS_SOURCES EXCLUDE REGEX "/(feat|glat|gloc|sile|silf|sill)\\.cc$")

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/config.h"
  "#define PACKAGE \"ots\"\n"
  "#define VERSION \"${OTS_VERSION}\"\n"
  "#define OTS_COLR_CYCLE_CHECK 1\n"
  "#define OTS_SYNTHESIZE_MISSING_GVAR 1\n")

add_library(ots STATIC ${OTS_SOURCES})
target_compile_features(ots PRIVATE cxx_std_17)
target_compile_definitions(ots PRIVATE HAVE_CONFIG_H)
target_include_directories(ots
  PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
  PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${WOFF2_INCLUDE_DIR}")
target_link_libraries(ots
  PRIVATE
    ZLIB::ZLIB
    "${WOFF2DEC_LIBRARY}"
    "${WOFF2COMMON_LIBRARY}"
    unofficial::brotli::brotlidec
    unofficial::brotli::brotlicommon)
set_target_properties(ots PROPERTIES EXPORT_NAME ots)
add_library(ots::ots ALIAS ots)

install(TARGETS ots EXPORT otsTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES
  include/opentype-sanitiser.h
  include/ots-memory-stream.h
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(EXPORT otsTargets
  NAMESPACE ots::
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/ots")
configure_package_config_file(otsConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/otsConfig.cmake"
  INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/ots")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/otsConfig.cmake"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/ots")
