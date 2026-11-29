# Compile a reviewed generated copy; managed dependency remains untouched.
idf_component_get_property(airboat_ws_dir espressif__esp_websocket_client COMPONENT_DIR)
idf_component_get_property(airboat_ws_lib espressif__esp_websocket_client COMPONENT_LIB)
idf_build_get_property(airboat_ws_python PYTHON)
set(airboat_ws_source "${airboat_ws_dir}/esp_websocket_client.c")
set(airboat_ws_patcher "${CMAKE_CURRENT_LIST_DIR}/../tools/patch_websocket_connect.py")
set(airboat_ws_generated "${CMAKE_BINARY_DIR}/airboat-vendor/esp_websocket_client.c")
execute_process(COMMAND "${airboat_ws_python}" "${airboat_ws_patcher}"
    "${airboat_ws_source}" "${airboat_ws_generated}"
    RESULT_VARIABLE airboat_ws_result ERROR_VARIABLE airboat_ws_error)
if(NOT airboat_ws_result EQUAL 0)
    message(FATAL_ERROR "AirBoat WebSocket patch failed: ${airboat_ws_error}")
endif()
get_target_property(airboat_ws_sources ${airboat_ws_lib} SOURCES)
list(REMOVE_ITEM airboat_ws_sources "esp_websocket_client.c" "${airboat_ws_source}")
list(APPEND airboat_ws_sources "${airboat_ws_generated}")
set_property(TARGET ${airboat_ws_lib} PROPERTY SOURCES "${airboat_ws_sources}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${airboat_ws_source}" "${airboat_ws_patcher}")
