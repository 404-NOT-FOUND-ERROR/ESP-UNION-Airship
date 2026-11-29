idf_component_register(SRCS "app_airboat_ui.c" "ui_face_raster.c" "ui_follow_control.c" "ui_device.c" "ui_peripherals.c" "ui_body_control.c" "ui_experience.c" "ui_comfort.c" "ui_presence.c" "ui_navigation.c" "ui_motor_bench.c" "ui_manual_control.c" "ui_remote.c" "dialogue_layout.c" "dialogue_font_idf.c" "app_follow_view.c" "app_expression_view.c" "app_audio_view.c" "app_connection_view.c" "platform_clock_idf.c" "platform_source_idf.c" "platform_response_idf.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    REQUIRES app_body_choreography app_visual_follow app_peripherals app_idle_play app_body_response app_experience app_remote esp-gsp esp_timer app_motor_control app_companion_state app_response app_expression_player app_companion_assets app_vision app_person_follow app_audio app_network app_xiaozhi app_settings app_imu)
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_bundle.cmake")
mosaico_gsp_add_ui_bundle(${COMPONENT_LIB} "ui/main.json")
# The standard generator retains headers and Windows depfile normalization.
# Move only the large CJK GFB into immutable application flash; ui_apps keeps
# the linked scene. Native preview uses the unlinked bundle with identical GFBs.
set_property(TARGET gsp-ui-apps-image PROPERTY EXCLUDE_FROM_ALL TRUE)
set(dialogue_gen "${CMAKE_CURRENT_BINARY_DIR}/gsp_gen_bundle")
set(dialogue_linked "${dialogue_gen}/linked/bundle.gspb")
set(dialogue_fonts "${dialogue_gen}/linked/airboat-dialogue-fonts.gspb")
get_property(dialogue_gspc GLOBAL PROPERTY ESP_GSPC_COMMAND)
if(NOT dialogue_gspc)
    message(FATAL_ERROR "The standard GSP compiler was not resolved")
endif()
add_custom_command(OUTPUT "${dialogue_linked}" "${dialogue_fonts}"
    COMMAND ${dialogue_gspc} font-link "${dialogue_gen}/bundle.gspb"
        --output-dir "${dialogue_gen}/linked" --catalog "${dialogue_fonts}"
    DEPENDS "${dialogue_gen}/bundle.gspb"
    VERBATIM)
target_add_binary_data(${COMPONENT_LIB} "${dialogue_fonts}" BINARY
    RENAME_TO airboat_dialogue_fonts ALIGN 64 DEPENDS "${dialogue_linked}")
partition_table_get_partition_info(dialogue_ui_size "--partition-name ui_apps" "size")
idf_build_get_property(dialogue_python PYTHON)
set(dialogue_ui_image "${CMAKE_BINARY_DIR}/airboat-linked-ui.bin")
add_custom_command(OUTPUT "${dialogue_ui_image}"
    COMMAND "${dialogue_python}"
        "${MOSAICO_UTILS_ROOT}/mosaico-tools/tools/pack_gsp_partition.py"
        --bundle "${dialogue_linked}" --output "${dialogue_ui_image}"
        --max-size "${dialogue_ui_size}"
    DEPENDS "${dialogue_linked}" "${dialogue_fonts}"
    VERBATIM)
add_custom_target(airboat-linked-ui-image ALL DEPENDS "${dialogue_ui_image}")
set_property(GLOBAL PROPERTY MOSAICO_SYSTEM_UPDATE_UI_APPS_IMAGE "${dialogue_ui_image}")
set_property(GLOBAL PROPERTY MOSAICO_SYSTEM_UPDATE_UI_APPS_TARGET airboat-linked-ui-image)
