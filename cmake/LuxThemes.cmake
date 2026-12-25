function(lux_select_theme_folders output given value)
  if(given)
    set(_folders "${value}")
  else()
    file(READ "${PROJECT_SOURCE_DIR}/themes/index.json" _index)
    string(JSON _count LENGTH "${_index}" themes)
    set(_folders "")
    if(_count GREATER 0)
      math(EXPR _last "${_count} - 1")
      foreach(_position RANGE ${_last})
        string(JSON _path GET "${_index}" themes ${_position} path)
        list(APPEND _folders "themes/${_path}")
      endforeach()
    endif()
  endif()
  set(${output} "${_folders}" PARENT_SCOPE)
endfunction()

function(lux_require_themes folders has_renderer)
  if(has_renderer AND NOT folders)
    message(FATAL_ERROR
      "LUX_THEMES is empty, but a target that contains a renderer is being "
      "built. List at least one theme folder, or leave LUX_THEMES unset to "
      "embed the official themes in themes/index.json.")
  endif()
endfunction()

function(lux_embed_themes target)
  cmake_parse_arguments(PARSE_ARGV 1 _arg "" "FUNCTION" "FOLDERS")
  if(NOT _arg_FUNCTION)
    set(_arg_FUNCTION EmbeddedThemes)
  endif()
  set(_ids "")
  set(_compiled "")
  set(_depends "${PROJECT_SOURCE_DIR}/cmake/LuxEmbedThemes.cmake")
  set(_official_root "${PROJECT_SOURCE_DIR}/themes")
  foreach(_folder IN LISTS _arg_FOLDERS)
    cmake_path(ABSOLUTE_PATH _folder BASE_DIRECTORY "${PROJECT_SOURCE_DIR}"
      NORMALIZE OUTPUT_VARIABLE _directory)
    if(NOT EXISTS "${_directory}/theme.json")
      message(FATAL_ERROR
        "LUX_THEMES lists ${_folder}, which has no theme.json.")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
      "${_directory}/theme.json")
    file(READ "${_directory}/theme.json" _manifest)
    string(JSON _id ERROR_VARIABLE _error GET "${_manifest}" id)
    if(_error OR NOT _id)
      message(FATAL_ERROR
        "${_folder}/theme.json has no id: ${_error}")
    endif()
    if(_id IN_LIST _ids)
      message(FATAL_ERROR "LUX_THEMES lists the theme ${_id} twice.")
    endif()
    cmake_path(GET _directory PARENT_PATH _parent)
    cmake_path(GET _directory FILENAME _name)
    if(_parent STREQUAL _official_root AND
        EXISTS "${_official_root}/${_name}.luxc")
      set(_file "${_official_root}/${_name}.luxc")
    else()
      if(LUX_THEME_TOOL)
        set(_tool "${LUX_THEME_TOOL}")
        set(_tool_depends "${LUX_THEME_TOOL}")
      elseif(NOT CMAKE_CROSSCOMPILING
          AND (TARGET lux-theme OR LUX_PORT STREQUAL "desktop"))
        set(_tool "$<TARGET_FILE:lux-theme>")
        set(_tool_depends lux-theme)
      else()
        message(FATAL_ERROR
          "${_folder} has no committed compiled theme, so the build compiles "
          "it with lux-theme. Set LUX_THEME_TOOL to a host copy of lux-theme.")
      endif()
      file(GLOB_RECURSE _files CONFIGURE_DEPENDS "${_directory}/*")
      list(LENGTH _ids _index)
      set(_file
        "${CMAKE_CURRENT_BINARY_DIR}/${target}_themes/${_index}_${_name}.luxc")
      add_custom_command(
        OUTPUT "${_file}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${CMAKE_CURRENT_BINARY_DIR}/${target}_themes"
        COMMAND "${_tool}" compile --output "${_file}" "${_directory}"
        DEPENDS ${_tool_depends} ${_files}
        COMMENT "Compiling theme ${_id}"
        VERBATIM)
    endif()
    list(APPEND _ids "${_id}")
    list(APPEND _compiled "${_file}")
    list(APPEND _depends "${_file}")
  endforeach()
  list(JOIN _ids "|" _id_text)
  list(JOIN _compiled "|" _compiled_text)
  set(_source "${CMAKE_CURRENT_BINARY_DIR}/${target}_embedded_themes.cc")
  add_custom_command(
    OUTPUT "${_source}"
    COMMAND "${CMAKE_COMMAND}"
      "-DOUTPUT=${_source}"
      "-DFUNCTION=${_arg_FUNCTION}"
      "-DIDS=${_id_text}"
      "-DCOMPILED=${_compiled_text}"
      -P "${PROJECT_SOURCE_DIR}/cmake/LuxEmbedThemes.cmake"
    DEPENDS ${_depends}
    COMMENT "Embedding themes into ${target}"
    VERBATIM)
  add_library(${target} STATIC "${_source}")
  target_link_libraries(${target} PRIVATE umbra::theme_runtime)
  lux_target_options(${target})
  lux_disable_exceptions(${target})
endfunction()
