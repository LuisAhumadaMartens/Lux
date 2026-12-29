find_package(Python3 COMPONENTS Interpreter REQUIRED)
include("${PROJECT_SOURCE_DIR}/cmake/LuxLayering.cmake")
cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}"
  CALL lux_write_link_graph
  "${PROJECT_BINARY_DIR}/layering/link-graph-$<CONFIG>.tsv")

set(_layering_check "${PROJECT_SOURCE_DIR}/tools/layering/check_layering.py")
add_test(NAME layering_include_test
  COMMAND "${Python3_EXECUTABLE}" "${_layering_check}"
    includes --root "${PROJECT_SOURCE_DIR}")
add_test(NAME layering_target_graph_test
  COMMAND "${Python3_EXECUTABLE}" "${_layering_check}"
    links --graph "${PROJECT_BINARY_DIR}/layering/link-graph-$<CONFIG>.tsv")
set_tests_properties(layering_include_test layering_target_graph_test
  PROPERTIES LABELS layering)

add_executable(umbra_wasm_smoke_test
  ../penumbra_interface/subtitle_charset_test.cc
  ../umbra_base_smoke_test.cc
  ../umbra/base/bit_reader_test.cc
  ../umbra/base/byte_reader_test.cc)
target_link_libraries(umbra_wasm_smoke_test PRIVATE
  penumbra::interface penumbra::subtitle_charset umbra::base GTest::gtest_main)
lux_target_options(umbra_wasm_smoke_test)
target_compile_options(umbra_wasm_smoke_test PRIVATE -fno-exceptions)
lux_add_test(TARGET umbra_wasm_smoke_test
  TEST_PREFIX "umbra_wasm_smoke_test."
  LABELS unit)

add_subdirectory(umbra)

find_program(LUX_NODE_EXECUTABLE NAMES node REQUIRED)

if(NOT CMAKE_CXX_FLAGS MATCHES "-pthread")
  add_subdirectory(../conformance_driver conformance_driver)
  lux_add_web_bindings(lux_web_conformance_bindings
    "'_lux_conformance_driver_create','_lux_conformance_driver_attach','_lux_conformance_driver_step','_lux_conformance_driver_destroy'")
  target_link_libraries(lux_web_conformance_bindings PRIVATE lux_test::conformance_driver)
  lux_add_test(NAME web_api_conformance_wasm_test
    COMMAND "${LUX_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/api-conformance.test.mjs"
    LABELS integration api_conformance)
  set_tests_properties(web_api_conformance_wasm_test PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endif()

lux_add_test(NAME web_ui_icon_assets_test
  COMMAND "${LUX_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/check_web_icon_assets.mjs"
    "${PROJECT_SOURCE_DIR}/design/icons/icons.json"
    "${PROJECT_BINARY_DIR}/web/ui/icon-url.mjs"
  LABELS integration)
lux_add_test(NAME web_bindings_test
  COMMAND "${LUX_NODE_EXECUTABLE}" --test
    "${PROJECT_SOURCE_DIR}/web/bindings.test.mjs"
  LABELS unit)
lux_add_test(NAME web_bindings_wasm_test
  COMMAND "${LUX_NODE_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/web/bindings.wasm.test.mjs"
    "$<TARGET_FILE:lux_web_bindings>"
    "$<BOOL:${LUX_THEME_RUNTIME_LOADER}>"
  LABELS integration)
if(LUX_THEME_RUNTIME_LOADER AND NOT LUX_THEME_FONTS)
  set(_font_fixture "${PROJECT_SOURCE_DIR}/test/fixtures/theme_fonts/font")
  set(_font_source "${CMAKE_CURRENT_BINARY_DIR}/font_fixture_embedded.cc")
  set(_embed "${PROJECT_SOURCE_DIR}/cmake/LuxEmbedThemes.cmake")
  add_custom_command(OUTPUT "${_font_source}"
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${_font_source}"
      -DFUNCTION=EmbeddedThemes -DIDS=cat.example.font
      "-DCOMPILED=${_font_fixture}.luxc" -P "${_embed}"
    DEPENDS "${_font_fixture}.luxc" "${_embed}"
    VERBATIM)
  add_executable(web_theme_font_fixture "${_font_source}"
    "${PROJECT_SOURCE_DIR}/web/bindings_entry.cc")
  get_target_property(_bindings_libraries lux_web_bindings LINK_LIBRARIES)
  get_target_property(_bindings_options lux_web_bindings LINK_OPTIONS)
  target_link_libraries(web_theme_font_fixture PRIVATE umbra::theme_runtime ${_bindings_libraries})
  target_link_options(web_theme_font_fixture PRIVATE ${_bindings_options})
  set_target_properties(web_theme_font_fixture PROPERTIES
    OUTPUT_NAME lux_web_bindings SUFFIX ".mjs")
  lux_target_options(web_theme_font_fixture)
  lux_add_test(NAME web_theme_fonts_wasm_test
    COMMAND "${LUX_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/theme_fonts.test.mjs"
      "$<TARGET_FILE:web_theme_font_fixture>" "${_font_fixture}.lux"
    LABELS integration)
endif()
lux_add_test(NAME web_theme_check_test
  COMMAND "${LUX_NODE_EXECUTABLE}" --test
    "${PROJECT_SOURCE_DIR}/web/theme_check.test.mjs"
  LABELS unit)
lux_add_test(NAME web_theme_check_wasm_test
  COMMAND "${LUX_NODE_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/web/theme_check.wasm.test.mjs"
    "$<TARGET_FILE:lux_theme_check>"
    "${PROJECT_SOURCE_DIR}/design/contract/corpus"
    "${PROJECT_SOURCE_DIR}/test/fuzz/theme_bundle_fuzzer/corpus"
  LABELS integration)
lux_add_test(NAME web_ad_timeline_wasm_test
  COMMAND "${LUX_NODE_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/web/ad_timeline.wasm.test.mjs"
    "$<TARGET_FILE:lux_web_bindings>"
    "${PROJECT_SOURCE_DIR}/test/api_conformance/ad_timelines"
  LABELS integration)
lux_add_test(NAME web_fetch_transport_test
  COMMAND "${LUX_NODE_EXECUTABLE}" --test
    "${PROJECT_SOURCE_DIR}/web/fetch_transport.test.mjs"
  LABELS unit)
lux_add_test(NAME web_source_buffer_queue_test
  COMMAND "${LUX_NODE_EXECUTABLE}" --test
    "${PROJECT_SOURCE_DIR}/web/source_buffer_queue.test.mjs"
  LABELS unit)
lux_add_test(NAME web_media_source_driver_test
  COMMAND "${LUX_NODE_EXECUTABLE}" --test
    "${PROJECT_SOURCE_DIR}/web/media_source_driver.test.mjs"
  LABELS unit)
lux_add_test(NAME web_audio_output_test
  COMMAND "${LUX_NODE_EXECUTABLE}" --test
    "${PROJECT_SOURCE_DIR}/web/audio_output.test.mjs"
  LABELS unit)
lux_add_test(NAME web_canvas_presenter_test
  COMMAND "${LUX_NODE_EXECUTABLE}" --test
    "${PROJECT_SOURCE_DIR}/web/canvas_presenter.test.mjs"
    "${PROJECT_SOURCE_DIR}/web/webcodecs_decoder.test.mjs"
  LABELS unit)
add_executable(web_fetch_http_bridge fetch_http_bridge.cc)
target_link_libraries(web_fetch_http_bridge PRIVATE penumbra::web_http)
target_compile_options(web_fetch_http_bridge PRIVATE -fno-exceptions)
target_link_options(web_fetch_http_bridge PRIVATE
  "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']"
  "-sEXPORTED_RUNTIME_METHODS=['UTF8ToString','stringToUTF8','lengthBytesUTF8','HEAPU8']"
  -sNO_EXIT_RUNTIME=1)
set_target_properties(web_fetch_http_bridge PROPERTIES SUFFIX ".mjs")
lux_target_options(web_fetch_http_bridge)
lux_add_test(NAME web_fetch_http_bridge_test
  COMMAND "${CMAKE_COMMAND}" -E env
    "LUX_FETCH_TEST_MODULE=$<TARGET_FILE:web_fetch_http_bridge>"
    "${LUX_NODE_EXECUTABLE}" --test
    "${CMAKE_CURRENT_SOURCE_DIR}/fetch_http_bridge.test.mjs"
  LABELS unit)

set(_conformance "${CMAKE_CURRENT_SOURCE_DIR}/../penumbra_conformance")
add_executable(web_fetch_transport_conformance EXCLUDE_FROM_ALL
  fetch_transport_conformance.cc
  "${_conformance}/conformance_fixture.cc"
  "${_conformance}/control_runner_adapter.cc"
  "${_conformance}/transport_suite.cc")
target_include_directories(web_fetch_transport_conformance PRIVATE
  "${_conformance}/include")
target_link_libraries(web_fetch_transport_conformance PRIVATE
  penumbra::web_http penumbra::web_port umbra::base_test_support GTest::gtest)
target_link_options(web_fetch_transport_conformance PRIVATE
  --no-entry
  -sASYNCIFY
  -sASYNCIFY_STACK_SIZE=65536
  "-sEXPORTED_FUNCTIONS=['_malloc','_free']"
  "-sEXPORTED_RUNTIME_METHODS=['ccall','stringToNewUTF8','UTF8ToString','stringToUTF8','lengthBytesUTF8','HEAPU8']"
  -sNO_EXIT_RUNTIME=1)
set_target_properties(web_fetch_transport_conformance PROPERTIES SUFFIX ".mjs")
lux_target_options(web_fetch_transport_conformance)

add_executable(web_port_conformance EXCLUDE_FROM_ALL
  port_conformance.cc
  "${_conformance}/callback_threading_suite.cc"
  "${_conformance}/capability_suite.cc"
  "${_conformance}/clock_suite.cc"
  "${_conformance}/component_suite.cc"
  "${_conformance}/conformance_fixture.cc"
  "${_conformance}/control_runner_adapter.cc"
  "${_conformance}/error_reporting_suite.cc"
  "${_conformance}/evidence_suite.cc"
  "${_conformance}/fallback_demuxer_suite.cc"
  "${_conformance}/flow_control_suite.cc"
  "${_conformance}/lifecycle_suite.cc"
  "${_conformance}/output_suite.cc"
  "${_conformance}/presentation_suite.cc"
  "${_conformance}/report.cc"
  "${_conformance}/seek_ticket_suite.cc"
  "${_conformance}/stream_provider_suite.cc"
  "${_conformance}/transport_suite.cc"
  "${_conformance}/truncation_suite.cc"
  "${_conformance}/url_player_suite.cc")
target_include_directories(web_port_conformance PRIVATE
  "${_conformance}/include")
target_link_libraries(web_port_conformance PRIVATE
  absl::cleanup
  penumbra::web_default penumbra::web_http penumbra::web_port
  umbra::base_test_support umbra::demux umbra::observability umbra::source
  GTest::gtest)
set(_web_port_fixture "${PROJECT_SOURCE_DIR}/test/umbra/demux/fixtures/webm_vp9_opus.webm")
set_property(TARGET web_port_conformance APPEND PROPERTY LINK_DEPENDS "${_web_port_fixture}")
target_link_options(web_port_conformance PRIVATE
  --no-entry
  -sASYNCIFY
  -sASYNCIFY_STACK_SIZE=262144
  -sSTACK_SIZE=1048576
  -sALLOW_MEMORY_GROWTH=1
  -sFORCE_FILESYSTEM=1
  "SHELL:--embed-file ${_web_port_fixture}@/fixtures/webm_vp9_opus.webm"
  "-sEXPORTED_FUNCTIONS=['_malloc','_free']"
  "-sEXPORTED_RUNTIME_METHODS=['ccall','FS','addFunction','removeFunction','stringToNewUTF8','UTF8ToString','stringToUTF8','lengthBytesUTF8','HEAPU8','HEAPU32','HEAPU64','HEAPF64']"
  -sMODULARIZE
  -sEXPORT_ES6
  -sNO_EXIT_RUNTIME=1)
set_target_properties(web_port_conformance PROPERTIES SUFFIX ".mjs")
lux_target_options(web_port_conformance)

lux_add_test(NAME web_bindings_copy_benchmark
  COMMAND "${LUX_NODE_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/web/bindings.copy-benchmark.mjs"
  LABELS benchmark)
lux_add_test(NAME web_bindings_codegen_test
  COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tools/web/generate_bindings.py" --check
  LABELS unit)
