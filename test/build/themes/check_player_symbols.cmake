execute_process(COMMAND "${NM}" "${BINARY}"
  OUTPUT_VARIABLE _symbols RESULT_VARIABLE _status ERROR_VARIABLE _error)
if(NOT _status EQUAL 0)
  message(FATAL_ERROR "${NM} failed on ${BINARY}: ${_error}")
endif()
if(NOT _symbols MATCHES "ThemeLibrary")
  message(FATAL_ERROR
    "${BINARY} holds no compiled theme reader, so the check proves nothing.")
endif()
foreach(_name
    ThemeResolver ValidateTheme UnpackBundle NormaliseSvgFiles ReadLayouts
    CompileTheme)
  if(_symbols MATCHES "${_name}")
    message(FATAL_ERROR
      "A player links ${_name}, which belongs to the theme parser.")
  endif()
endforeach()
