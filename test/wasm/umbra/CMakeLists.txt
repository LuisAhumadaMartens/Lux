find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
set(_tests "${PROJECT_SOURCE_DIR}/test")
set(_tool "${PROJECT_SOURCE_DIR}/tools/wasm/test_exclusions.py")
set(_list "${_tests}/wasm/excluded_tests.toml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${_tool}" "${_list}")
file(GLOB_RECURSE _test_files CONFIGURE_DEPENDS "${_tests}/umbra/*_test.cc")

set(LUX_GTEST_ONE_PROCESS ON)
add_link_options(-sNODERAWFS=1 -sSTACK_SIZE=5242880 -sEXIT_RUNTIME=1)
set(_threaded "")
if(CMAKE_CXX_FLAGS MATCHES "-pthread")
  set(_threaded --threaded)
  add_link_options(-sPROXY_TO_PTHREAD=1 -sDEFAULT_PTHREAD_STACK_SIZE=5242880)
endif()

execute_process(
  COMMAND "${Python3_EXECUTABLE}" -B "${_tool}" emit --list "${_list}"
    ${_threaded} --output "${CMAKE_CURRENT_BINARY_DIR}/excluded.cmake"
  COMMAND_ERROR_IS_FATAL ANY)
include("${CMAKE_CURRENT_BINARY_DIR}/excluded.cmake")

add_subdirectory("${_tests}/penumbra_conformance" penumbra_conformance)
add_subdirectory("${_tests}/penumbra_interface" penumbra_interface)
set(_directories
  abr ads ads_player ads_ui base codec demux drm fetch manifest observability
  pipeline player player_ui settings source text theme ui)
foreach(_directory IN LISTS _directories)
  add_subdirectory("${_tests}/umbra/${_directory}" "${_directory}")
endforeach()

set(_built "")
foreach(_directory IN LISTS _directories)
  get_property(_targets DIRECTORY "${_tests}/umbra/${_directory}"
    PROPERTY BUILDSYSTEM_TARGETS)
  foreach(_target IN LISTS _targets)
    get_target_property(_sources ${_target} SOURCES)
    get_target_property(_source_dir ${_target} SOURCE_DIR)
    set(_kept "")
    foreach(_source IN LISTS _sources)
      get_filename_component(_path "${_source}" ABSOLUTE
        BASE_DIR "${_source_dir}")
      file(RELATIVE_PATH _relative "${PROJECT_SOURCE_DIR}" "${_path}")
      if(NOT _relative IN_LIST LUX_WASM_EXCLUDED_FILES)
        list(APPEND _kept "${_source}")
        string(APPEND _built "${_path}\n")
      endif()
    endforeach()
    set_property(TARGET ${_target} PROPERTY SOURCES "${_kept}")
  endforeach()
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/built-sources.txt" "${_built}")
execute_process(
  COMMAND "${Python3_EXECUTABLE}" -B "${_tool}" check --list "${_list}"
    ${_threaded} --root "${PROJECT_SOURCE_DIR}"
    --built "${CMAKE_CURRENT_BINARY_DIR}/built-sources.txt"
  RESULT_VARIABLE _status)
if(NOT _status EQUAL 0)
  message(FATAL_ERROR
    "Every Umbra test must be built for WebAssembly or listed in ${_list}.")
endif()

get_property(_programs GLOBAL PROPERTY LUX_GTEST_PROGRAMS)
set(_program_files "")
foreach(_program IN LISTS _programs)
  list(APPEND _program_files "$<TARGET_FILE:${_program}>")
endforeach()
lux_add_test(NAME wasm_test_exclusion_names
  COMMAND "${Python3_EXECUTABLE}" -B "${_tool}" names --list "${_list}"
    ${_threaded} --emulator ${CMAKE_CROSSCOMPILING_EMULATOR}
    --programs ${_program_files}
  LABELS unit)
