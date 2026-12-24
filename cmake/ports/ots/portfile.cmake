vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO khaledhosny/ots
    REF "v${VERSION}"
    SHA512 a5339058ff087a16b60268bd9d0eade8fc1955460f418b0cf0db415f124c0dfb855d8eba2c2d812730154c4ecfce8e7b697636a6938fd4f3326ff9c1482d47a9
    HEAD_REF main
)

file(COPY "${CMAKE_CURRENT_LIST_DIR}/CMakeLists.txt"
     "${CMAKE_CURRENT_LIST_DIR}/otsConfig.cmake.in"
     DESTINATION "${SOURCE_PATH}")

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        "-DOTS_VERSION=${VERSION}"
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/ots)
vcpkg_copy_pdbs()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
