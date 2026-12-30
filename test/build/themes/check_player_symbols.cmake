execute_process(COMMAND "${NM}" "${BINARY}"
  OUTPUT_VARIABLE _symbols RESULT_VARIABLE _status ERROR_VARIABLE _error)
if(NOT _status EQUAL 0)
  message(FATAL_ERROR "${NM} failed on ${BINARY}: ${_error}")
endif()
if(NOT _symbols MATCHES "ThemeLibrary")
  message(FATAL_ERROR
    "${BINARY} holds no compiled theme reader, so the check proves nothing.")
endif()
if(RUNTIME_LOADER AND THEME_FONTS)
  if(NOT _symbols MATCHES "CreateOpenTypeSanitiser")
    message(FATAL_ERROR "A player with runtime fonts must link the sanitiser.")
  endif()
elseif(_symbols MATCHES "CreateOpenTypeSanitiser")
  message(FATAL_ERROR "A player without runtime fonts linked the sanitiser.")
endif()
if(RUNTIME_LOADER AND THEME_SIGNATURES)
  if(NOT _symbols MATCHES "VerifyThemeSignature")
    message(FATAL_ERROR
      "A player that verifies theme signatures must link the verifier.")
  endif()
else()
  foreach(_name
      VerifyThemeSignature ReadSigstoreBundle ReadTrustSnapshot
      EmbeddedTrustSnapshotJson)
    if(_symbols MATCHES "${_name}")
      message(FATAL_ERROR
        "A player without theme signatures links ${_name}, which belongs to "
        "the signature verifier.")
    endif()
  endforeach()
endif()
if(RUNTIME_LOADER)
  if(NOT _symbols MATCHES "ThemeResolver")
    message(FATAL_ERROR "A player with the runtime loader must link the parser.")
  endif()
  return()
endif()
foreach(_name
    ThemeResolver ValidateTheme UnpackBundle NormaliseSvgFiles ReadLayouts
    CompileTheme)
  if(_symbols MATCHES "${_name}")
    message(FATAL_ERROR
      "A player links ${_name}, which belongs to the theme parser.")
  endif()
endforeach()
